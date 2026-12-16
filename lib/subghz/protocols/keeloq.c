#include "keeloq.h"
#include "keeloq_common.h"

#include "../subghz_keystore.h"
#include <m-array.h>

#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"
#include "common.h"

#include "../blocks/custom_btn_i.h"
#include "../subghz_keystore_i.h"

#define TAG "SubGhzProtocolKeeloq"

// Monarch discriminator, constant per remote but not the same constant on every remote.
// The received value is kept in generic.seed so the encoder can reproduce it.
#define KEELOQ_MONARCH_DISCRIMINATOR_A 0x100u
#define KEELOQ_MONARCH_DISCRIMINATOR_B 0x280u

// KEY discriminator, constant. Only one remote seen so far - add values here if another
// one turns up with a different constant.
#define KEELOQ_KEY_DISCRIMINATOR 0x2FFu

// Phantom/Hiland (HCS300) discriminator. The hop's 12-bit discriminator field carries
// serial & 0x3FF in its low 10 bits; the top 2 bits differ per remote and the receiver
// ignores them, so the field as received is kept in generic.seed - like Monarch - and sent
// back unchanged.
#define KEELOQ_PHANTOM_HILAND_DISC_MASK   0xFFFu
#define KEELOQ_PHANTOM_HILAND_SERIAL_MASK 0x3FFu

// DEA Mio (HCS300) discriminator: serial & 0x3FF in the low 10 bits, the two OVR flags above
// them. The encoder chip sets an OVR bit each time its counter wraps and never clears it, and
// remotes turn up with the bits both set and both clear - a receiver ignores them, but a clone
// standing in for an original should send what the original sends, so the field as received is
// kept in generic.seed like Phantom/Hiland.
#define KEELOQ_DEA_MIO_DISC_MASK   0xFFFu
#define KEELOQ_DEA_MIO_SERIAL_MASK 0x3FFu
// The only bits of the field the decoder matches, so the only ones that prove a remembered
// discriminator belongs to this serial
#define KEELOQ_DEA_MIO_MATCH_MASK  0x0FFu
// Both OVR bits set - what a remote created from scratch gets, and what every capture this
// was originally built from carried
#define KEELOQ_DEA_MIO_OVR_SET     0xC00u

// Stilmatic (R-Tech, Grow Swing, other rebrands) discriminator: 12-bit serial by default,
// with 8-bit and 10-bit rebrands also seen in the wild. The decoder matches the low 8 bits
// (same as the generic check) and keeps the full 12-bit discriminator in generic.seed so
// the encoder reproduces it verbatim, falling back to serial & 0xFFF when unset.
#define KEELOQ_STILMATIC_DISC_MASK  0xFFFu
#define KEELOQ_STILMATIC_MATCH_MASK 0x0FFu

/** Forced resync packs, counter mode 7 and up: the codes a DoorHan Smart clone sends,
 * taken off the air, one table per board family. Each entry is one frame - an offset on
 * the base counter, which wraps as the counter does so one table fits any base, and
 * whether it carries the real button code or button 0. A pack marked absolute holds the
 * counters themselves instead, for a clone that ignores its own counter here.
 *
 * A receiver resyncs only on two transmissions with consecutive counters, so the offsets
 * come in consecutive pairs and no single frame can resync anything. Every hop between
 * pairs stays inside the receiver resync window, measured at 13108..21844, and the pairs
 * cover the whole counter space, which is what makes a pack work from any receiver state.
 *
 * The clone sends the long packs with each code two or three times over, for air margin.
 * They go out once here - the pack is one upload, and tripling it would ask for 20KB
 * against the 8KB a KeeLoq send reserves. Repeating the upload instead would work the gate
 * twice: a receiver that resynced on the first pass reads the second as a fresh walk */
typedef struct {
    uint16_t offset;
    bool real_btn;
    uint8_t repeat; //< frames sent back to back on this counter
} KeeloqResyncFrame;

typedef struct {
    const KeeloqResyncFrame* frames;
    uint8_t count;
    bool absolute; //< counters are sent as they stand, not as offsets on the file counter
} KeeloqResyncPack;

// Oldest boards. Hops of 15998, the fourth cut short so the closing pair - two counters
// behind the base, and carrying the button like the opening pair - is one 16000 hop away
// clang-format off
static const KeeloqResyncFrame keeloq_resync_pack_old[] = {
    {0, true, 1},      {1, true, 1},      {15999, false, 1}, {16000, false, 1},
    {31997, false, 1}, {31998, false, 1}, {47995, false, 1}, {47996, false, 1},
    {49533, false, 1}, {49534, false, 1}, {65534, true, 1},  {65535, true, 1},
};
// clang-format on

// DHRE, most of the newer boards and the swing gate clones, which all send this one.
// Four pairs 0x3334 apart, then back to the base pair, which is what lands
// clang-format off
static const KeeloqResyncFrame keeloq_resync_pack_dhre[] = {
    {0, true, 1},      {1, true, 1},      {13108, false, 1}, {13109, false, 1},
    {26216, false, 1}, {26217, false, 1}, {39324, false, 1}, {39325, false, 1},
    {52432, false, 1}, {52433, false, 1}, {0, false, 1},     {1, true, 1},
};
// clang-format on

// CV01 roller shutter boards and other old boards. The base counter with its top bit set,
// then one behind and one ahead. No walk, so this is the one pack that needs the file
// counter to be close to the remote's
static const KeeloqResyncFrame keeloq_resync_pack_cv01[] = {
    {0x8000, true, 2},
    {65535, true, 2},
    {1, true, 2},
};

// Phantom/Hiland clone remotes. One absolute pair and no walk: the clone ignores its own
// counter here - the same remote sits in the low single digits in its normal mode - and
// sends 0xFFFE then 0xFFFF, three frames each, inside a single press. That resyncs any
// receiver holding a counter in the 32768 below 0xFFFE, which is the half of the space a
// receiver that has drifted forward is in
static const KeeloqResyncFrame keeloq_resync_pack_phantom[] = {
    {0xFFFE, true, 3},
    {0xFFFF, true, 3},
};

static const KeeloqResyncPack keeloq_resync_packs[] = {
    {keeloq_resync_pack_old, COUNT_OF(keeloq_resync_pack_old), false},
    {keeloq_resync_pack_dhre, COUNT_OF(keeloq_resync_pack_dhre), false},
    {keeloq_resync_pack_cv01, COUNT_OF(keeloq_resync_pack_cv01), false},
    {keeloq_resync_pack_phantom, COUNT_OF(keeloq_resync_pack_phantom), true},
};

// First counter mode that sends a pack instead of stepping the counter
#define KEELOQ_COUNTER_MODE_PACK 7u

// Frames in the widest pack. The app sizes the send block it holds for KeeLoq off this
// number, so a wider pack has to be paired with a wider row there
#define KEELOQ_UPLOAD_PACK_FRAMES 12u

// Upload entries one frame takes: 24 preamble and sync, 128 data, 2 status, 2 end. Both
// the KeeLoq and the Superrollo framing come out at the same count. Only the pack modes
// need room for more than one frame, so the buffer is grown for them instead of always
// carrying it.
#define KEELOQ_UPLOAD_FRAME 156u

// Half-rate KeeLoq. The HCS200/HCS300/HCS301 encoders carry a baud-rate-select field, so
// the very same 66-bit frame also ships at Te=200us (KEELOQ_TE_FAST) instead of the usual 400us.
// Te is locked from the sync gap, which is 10*Te and so unambiguous between the two rates,
// and every later timing check is scaled by it. Nothing else about the frame changes.

// The sync gap is what decides the rate: 10*Te, so 2000us for the half rate against 4000us
// for the standard one. The half rate locks on Te 165..235us and the standard rate starts at
// Te 300us (keeping its +45% upper margin to 5800us), leaving a 2350..3000us dead zone so
// ~250us 66-bit remotes cannot false-trigger either branch.
#define KEELOQ_TE_FAST_GAP_DELTA 350u
#define KEELOQ_TE_STD_GAP_MIN    3000u

//variable used to bypass CounterMode settings if user just change Counter or Button
static bool bypass = false;

static const SubGhzBlockConst subghz_protocol_keeloq_const = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 180,
    .min_count_bit_for_found = 64,
};

// Tolerance scaled with the locked Te so the two rates cannot be confused:
// 400 -> 180 (unchanged), 200 -> 90.
static inline uint32_t subghz_protocol_keeloq_te_delta(uint32_t te) {
    return (te * (uint32_t)subghz_protocol_keeloq_const.te_delta) /
           (uint32_t)subghz_protocol_keeloq_const.te_short;
}

// Accept only the two rates the encoders actually use; anything else read from a file
// falls back to the standard rate.
static inline uint32_t subghz_protocol_keeloq_te_sanitize(uint32_t te) {
    return (te == KEELOQ_TE_FAST) ? KEELOQ_TE_FAST :
                                    (uint32_t)subghz_protocol_keeloq_const.te_short;
}

// Which of the two rates a measured Te belongs to. The decoder works from the Te it
// actually measured, so that an encoder running its RC oscillator a few percent off
// nominal still has its long element inside the tolerance instead of reading as the end
// of the frame; the file only ever records the nominal rate.
static inline uint32_t subghz_protocol_keeloq_te_nominal(uint32_t te) {
    return (te * 2 < KEELOQ_TE_FAST + (uint32_t)subghz_protocol_keeloq_const.te_short) ?
               KEELOQ_TE_FAST :
               (uint32_t)subghz_protocol_keeloq_const.te_short;
}

/** Phantom/Hiland hop discriminator
 * @param serial Serial number (28bit)
 * @param seed Discriminator as received, 0 if unknown
 * @return seed if its low 10 bits belong to this serial, else serial & 0x3FF (12bit) */
static inline uint16_t subghz_protocol_keeloq_phantom_hiland_disc(uint32_t serial, uint32_t seed) {
    uint16_t disc = (uint16_t)seed & KEELOQ_PHANTOM_HILAND_DISC_MASK;
    if((disc & KEELOQ_PHANTOM_HILAND_SERIAL_MASK) !=
       (uint16_t)(serial & KEELOQ_PHANTOM_HILAND_SERIAL_MASK)) {
        disc = (uint16_t)(serial & KEELOQ_PHANTOM_HILAND_SERIAL_MASK);
    }
    return disc;
}

/** DEA Mio hop discriminator
 * @param serial Serial number (28bit)
 * @param seed Discriminator as received, 0 if unknown
 * @return seed if it belongs to this serial, else serial & 0x3FF with both OVR bits set (12bit) */
static inline uint16_t subghz_protocol_keeloq_dea_mio_disc(uint32_t serial, uint32_t seed) {
    uint16_t disc = (uint16_t)seed & KEELOQ_DEA_MIO_DISC_MASK;
    if((seed == 0) ||
       ((disc & KEELOQ_DEA_MIO_MATCH_MASK) != (uint16_t)(serial & KEELOQ_DEA_MIO_MATCH_MASK))) {
        disc = (uint16_t)(serial & KEELOQ_DEA_MIO_SERIAL_MASK) | KEELOQ_DEA_MIO_OVR_SET;
    }
    return disc;
}

/** Stilmatic hop discriminator
 * @param serial Serial number (28bit)
 * @param seed Discriminator as received
 * @return seed if its low 8 bits belong to this serial, else serial & 0xFFF (12bit) */
static inline uint16_t subghz_protocol_keeloq_stilmatic_disc(uint32_t serial, uint32_t seed) {
    uint16_t disc = (uint16_t)seed & KEELOQ_STILMATIC_DISC_MASK;
    if((disc & KEELOQ_STILMATIC_MATCH_MASK) != (uint16_t)(serial & KEELOQ_STILMATIC_MATCH_MASK)) {
        disc = (uint16_t)(serial & KEELOQ_STILMATIC_DISC_MASK);
    }
    return disc;
}

struct SubGhzProtocolDecoderKeeloq {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint16_t header_count;
    uint32_t te; // Te locked from the sync gap: 400 (standard) or 200 (half rate)
    SubGhzKeystore* keystore;
    const char* manufacture_name;

    FuriString* manufacture_from_file;
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderKeeloq);

struct SubGhzProtocolEncoderKeeloq {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    SubGhzKeystore* keystore;
    const char* manufacture_name;

    FuriString* manufacture_from_file;
    size_t upload_max;
    uint32_t te; // Te to transmit at, taken from the file's TE field
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderKeeloq);

typedef enum {
    KeeloqDecoderStepReset = 0,
    KeeloqDecoderStepCheckPreambula,
    KeeloqDecoderStepSaveDuration,
    KeeloqDecoderStepCheckDuration,
} KeeloqDecoderStep;

static uint8_t keeloq_counter_mode = 0;

static inline bool keeloq_counter_mode_is_pack(void) {
    return keeloq_counter_mode >= KEELOQ_COUNTER_MODE_PACK;
}

/** Pack the counter mode selects, the last one for a mode number past the end */
static const KeeloqResyncPack* keeloq_counter_mode_pack(void) {
    size_t index = keeloq_counter_mode - KEELOQ_COUNTER_MODE_PACK;
    if(index >= COUNT_OF(keeloq_resync_packs)) {
        index = COUNT_OF(keeloq_resync_packs) - 1u;
    }
    return &keeloq_resync_packs[index];
}

static size_t keeloq_resync_pack_frames(const KeeloqResyncPack* pack) {
    size_t frames = 0;
    for(uint8_t i = 0; i < pack->count; i++) {
        frames += pack->frames[i].repeat;
    }
    return frames;
}

const SubGhzProtocolDecoder subghz_protocol_keeloq_decoder = {
    .alloc = subghz_protocol_decoder_keeloq_alloc,
    .free = subghz_protocol_decoder_keeloq_free,

    .feed = subghz_protocol_decoder_keeloq_feed,
    .reset = subghz_protocol_decoder_keeloq_reset,

    .get_hash_data = subghz_protocol_decoder_common_get_hash_data,
    .serialize = subghz_protocol_decoder_keeloq_serialize,
    .deserialize = subghz_protocol_decoder_keeloq_deserialize,
    .get_string = subghz_protocol_decoder_keeloq_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_keeloq_encoder = {
    .alloc = subghz_protocol_encoder_keeloq_alloc,
    .free = subghz_protocol_encoder_keeloq_free,

    .deserialize = subghz_protocol_encoder_keeloq_deserialize,
    .stop = subghz_protocol_encoder_keeloq_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_keeloq = {
    .name = SUBGHZ_PROTOCOL_KEELOQ_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_868 | SubGhzProtocolFlag_315 |
            SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load |
            SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_keeloq_decoder,
    .encoder = &subghz_protocol_keeloq_encoder,
};

/** 
 * Analysis of received data
 * @param instance Pointer to a SubGhzBlockGeneric* instance
 * @param keystore Pointer to a SubGhzKeystore* instance
 * @param manufacture_name
 */
static uint32_t subghz_protocol_keeloq_check_remote_controller(
    SubGhzBlockGeneric* instance,
    SubGhzKeystore* keystore,
    const char** manufacture_name);

/**
 * Defines the button value for the current btn_id
 * Basic set | 0x1 | 0x2 | 0x4 | 0x8 | 0xA or Special Learning Code |
 * @param last_btn_code Candidate for the last button
 * @return Button code
 */
static uint8_t subghz_protocol_keeloq_get_btn_code(uint8_t last_btn_code);

/**
 * Clear the keystore's manufacture name if it points into a string that is about to be freed.
 * Deserializing a key file makes keystore->mfname point at the instance's manufacture_from_file,
 * and the keystore belongs to the environment, which outlives the instance.
 * @param keystore Pointer to a SubGhzKeystore instance
 * @param manufacture_from_file The instance's manufacture string that is going to be freed
 */
static void subghz_protocol_keeloq_release_manufacture_name(
    SubGhzKeystore* keystore,
    FuriString* manufacture_from_file) {
    if(keystore->mfname == furi_string_get_cstr(manufacture_from_file)) {
        keystore->mfname = "";
    }
}

void* subghz_protocol_encoder_keeloq_alloc(SubGhzEnvironment* environment) {
    SubGhzProtocolEncoderKeeloq* instance = subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderKeeloq), &subghz_protocol_keeloq, 3, KEELOQ_UPLOAD_FRAME);
    instance->keystore = subghz_environment_get_keystore(environment);
    instance->manufacture_from_file = furi_string_alloc();
    instance->upload_max = KEELOQ_UPLOAD_FRAME;
    instance->te = subghz_protocol_keeloq_const.te_short;
    return instance;
}

void subghz_protocol_encoder_keeloq_free(void* context) {
    furi_assert(context);
    SubGhzProtocolEncoderKeeloq* instance = context;
    subghz_protocol_keeloq_release_manufacture_name(
        instance->keystore, instance->manufacture_from_file);
    furi_string_free(instance->manufacture_from_file);
    free(instance->encoder.upload);
    free(instance);
}

/** 
 * Key generation from simple data
 * @param instance Pointer to a SubGhzProtocolEncoderKeeloq* instance
 * @param btn Button number, 4 bit
 * @param counter_up increasing the counter if the value is true
 */
static bool subghz_protocol_keeloq_gen_data(
    SubGhzProtocolEncoderKeeloq* instance,
    uint8_t btn,
    bool counter_up,
    bool skip_btn_check) {
    // No mf name set? -> set to ""
    if(instance->manufacture_name == 0x0) {
        instance->manufacture_name = "";
    }
    // add gendata part
    ProgMode prog_mode = subghz_custom_btn_get_prog_mode();
    if(!skip_btn_check && !keeloq_counter_mode_is_pack()) {
        // Save original button
        if(subghz_custom_btn_get_original() == 0) {
            subghz_custom_btn_set_original(btn);
        }

        // Prog mode checks and extra fixage of MF Names
        if(prog_mode == PROG_MODE_KEELOQ_BFT) {
            instance->manufacture_name = "BFT";
        } else if(prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
            instance->manufacture_name = "Aprimatic";
        } else if(prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
            instance->manufacture_name = "Dea_Mio";
        } else if(prog_mode == PROG_MODE_KEELOQ_ERREKA) {
            instance->manufacture_name = "Erreka";
        }
        // Custom button (programming mode button) for BFT, Aprimatic, Dea_Mio, Erreka
        uint8_t klq_last_custom_btn = 0xA;
        if((strcmp(instance->manufacture_name, "BFT") == 0) ||
           (strcmp(instance->manufacture_name, "Aprimatic") == 0) ||
           (strcmp(instance->manufacture_name, "Dea_Mio") == 0) ||
           (strcmp(instance->manufacture_name, "Erreka") == 0) ||
           (strcmp(instance->manufacture_name, "NICE_MHOUSE") == 0)) {
            klq_last_custom_btn = 0xF;
        } else if(
            (strcmp(instance->manufacture_name, "FAAC_RC,XT") == 0) ||
            (strcmp(instance->manufacture_name, "Monarch") == 0) ||
            (strcmp(instance->manufacture_name, "NICE_Smilo") == 0) ||
            (strcmp(instance->manufacture_name, "Genius_Bravo") == 0)) {
            klq_last_custom_btn = 0xB;
        } else if(
            (strcmp(instance->manufacture_name, "Novoferm") == 0) ||
            (strcmp(instance->manufacture_name, "FAAC_FIX") == 0) ||
            (strcmp(instance->manufacture_name, "Stilmatic") == 0)) {
            klq_last_custom_btn = 0x9;
        } else if(
            (strcmp(instance->manufacture_name, "EcoStar") == 0) ||
            (strcmp(instance->manufacture_name, "Sommer") == 0)) {
            klq_last_custom_btn = 0x6;
        } else if((strcmp(instance->manufacture_name, "AN-Motors") == 0)) {
            klq_last_custom_btn = 0xC;
        } else if((strcmp(instance->manufacture_name, "Cardin_S449") == 0)) {
            klq_last_custom_btn = 0xD;
        }

        btn = subghz_protocol_keeloq_get_btn_code(klq_last_custom_btn);
    }
    // end gendata part
    // override button if we change it with signal settings button editor
    if(subghz_block_generic_global_button_override_get(&btn)) {
        FURI_LOG_D(TAG, "Button sucessfully changed to 0x%X", btn);
    }

    uint32_t fix = 0;

    if(strcmp(instance->manufacture_name, "Pecinin") == 0) {
        // No button code in fix
        fix = instance->generic.serial;
    } else {
        fix = (uint32_t)btn << 28 | instance->generic.serial;
    }

    uint32_t hop = 0;
    uint64_t man = 0;
    uint64_t code_found_reverse;
    int res = 0;

    // programming mode on / off conditions
    if(strcmp(instance->manufacture_name, "BFT") == 0) {
        // BFT programming mode on / off conditions
        if(btn == 0xF) {
            prog_mode = PROG_MODE_KEELOQ_BFT;
        } else if(prog_mode == PROG_MODE_KEELOQ_BFT) {
            prog_mode = PROG_MODE_OFF;
        }
    } else if(strcmp(instance->manufacture_name, "Aprimatic") == 0) {
        // Aprimatic programming mode on / off conditions
        if(btn == 0xF) {
            prog_mode = PROG_MODE_KEELOQ_APRIMATIC;
        } else if(prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
            prog_mode = PROG_MODE_OFF;
        }
    } else if(strcmp(instance->manufacture_name, "Dea_Mio") == 0) {
        // Dea_Mio programming mode on / off conditions
        if(btn == 0xF) {
            prog_mode = PROG_MODE_KEELOQ_DEA_MIO;
        } else if(prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
            prog_mode = PROG_MODE_OFF;
        }
    } else if(strcmp(instance->manufacture_name, "Erreka") == 0) {
        // Erreka programming mode on / off conditions
        if(btn == 0xF) {
            prog_mode = PROG_MODE_KEELOQ_ERREKA;
        } else if(prog_mode == PROG_MODE_KEELOQ_ERREKA) {
            prog_mode = PROG_MODE_OFF;
        }
    }
    subghz_custom_btn_set_prog_mode(prog_mode);

    // In BFT and Erreka programming mode we transmit the seed in the hop part, in the clear,
    // like the original remote does
    if((prog_mode == PROG_MODE_KEELOQ_BFT) || (prog_mode == PROG_MODE_KEELOQ_ERREKA)) {
        hop = instance->generic.seed;
    } else if(prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
        // If we using Aprimatic programming mode we will trasmit some strange looking hop value, why? cuz manufacturer did it this way :)
        hop = 0x1A2B3C4D;
    } else if(prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
        // If we using DEA Mio programming mode we will trasmit only FIX value with button code 0xF, hop is zero
        hop = 0x00000000;
    }
    if(counter_up && prog_mode == PROG_MODE_OFF) {
        // Counter increment conditions

        if(keeloq_counter_mode == 0 || bypass) {
            // Check for OFEX (overflow experimental) mode
            if(furi_hal_subghz_get_rolling_counter_mult() != -0x7FFFFFFF || bypass) {
                bypass = false;
                // standart counter mode. PULL data from subghz_block_generic_global variables
                if(!subghz_block_generic_global_counter_override_get(&instance->generic.cnt)) {
                    // if counter_override_get return FALSE then counter was not changed and we increase counter by standart mult value
                    if((instance->generic.cnt + furi_hal_subghz_get_rolling_counter_mult()) >
                       0xFFFF) {
                        instance->generic.cnt = 0;
                    } else {
                        instance->generic.cnt += furi_hal_subghz_get_rolling_counter_mult();
                    }
                }
            } else {
                if((instance->generic.cnt + 0x1) > 0xFFFF) {
                    instance->generic.cnt = 0;
                } else if(instance->generic.cnt >= 0x1 && instance->generic.cnt != 0xFFFE) {
                    instance->generic.cnt = 0xFFFE;
                } else {
                    instance->generic.cnt++;
                }
            }
        } else if(keeloq_counter_mode == 1) {
            // Mode 1
            // 0000 / 0001 / FFFE / FFFF
            if((instance->generic.cnt + 0x1) > 0xFFFF) {
                instance->generic.cnt = 0;
            } else if(instance->generic.cnt >= 0x1 && instance->generic.cnt != 0xFFFE) {
                instance->generic.cnt = 0xFFFE;
            } else {
                instance->generic.cnt++;
            }
        } else if(keeloq_counter_mode == 2) {
            // Mode 2
            // + 0x3333 each time
            if((instance->generic.cnt + 0x3333) > 0xFFFF) {
                instance->generic.cnt = 0;
            } else {
                instance->generic.cnt += 0x3333;
            }
        } else if(keeloq_counter_mode == 3) {
            // Mode 3
            // 0x8006 / 0x8007 / 0x0006 / 0x0007
            if(instance->generic.cnt != 0x8006 && instance->generic.cnt != 0x8007 &&
               instance->generic.cnt != 0x0006) {
                instance->generic.cnt = 0x8006;
            } else if(instance->generic.cnt == 0x8007) {
                instance->generic.cnt = 0x0006;
            } else {
                instance->generic.cnt++;
            }

        } else if(keeloq_counter_mode == 4) {
            // Mode 4
            // 0x807B / 0x807C / 0x007B / 0x007C
            if(instance->generic.cnt != 0x807B && instance->generic.cnt != 0x807C &&
               instance->generic.cnt != 0x007B) {
                instance->generic.cnt = 0x807B;
            } else if(instance->generic.cnt == 0x807C) {
                instance->generic.cnt = 0x007B;
            } else {
                instance->generic.cnt++;
            }
        } else if(keeloq_counter_mode == 5) {
            // Mode 5
            // 0000 / FFFF
            if((instance->generic.cnt + 0x1) > 0xFFFF) {
                instance->generic.cnt = 0;
            } else {
                instance->generic.cnt = 0xFFFF;
            }
        } else if(keeloq_counter_mode == 6) {
            // Mode 6 - Freeze counter
        } else {
            // Pack modes set the counter per frame and leave the base alone, nothing to step
        }
    }
    if(prog_mode == PROG_MODE_OFF) {
        // Protocols that do not use encryption
        if(strcmp(instance->manufacture_name, "Unknown") == 0) {
            // Simple Replay of received code
            code_found_reverse = subghz_protocol_blocks_reverse_key(
                instance->generic.data, instance->generic.data_count_bit);
            hop = code_found_reverse & 0x00000000ffffffff;
        } else if(strcmp(instance->manufacture_name, "AN-Motors") == 0) {
            // An-Motors encode
            hop = (instance->generic.cnt & 0xFF) << 24 | (instance->generic.cnt & 0xFF) << 16 |
                  (btn & 0xF) << 12 | 0x404;
        } else if(strcmp(instance->manufacture_name, "HCS101") == 0) {
            // HCS101 Encode
            hop = instance->generic.cnt << 16 | (btn & 0xF) << 12 | 0x000;
        } else {
            // Protocols that use encryption
            uint32_t decrypt = (uint32_t)btn << 28 |
                               (instance->generic.serial & 0x3FF)
                                   << 16 | //ToDo in some protocols the discriminator is 0
                               instance->generic.cnt;

            if(strcmp(instance->manufacture_name, "Aprimatic") == 0) {
                // Aprimatic uses 12bit serial number + 2bit APR1 "parity" bit in front of it replacing first 2 bits of serial
                // Thats in theory! We need to check if this is true for all Aprimatic remotes but we got only 3 recordings to test
                // For now lets assume that this is true for all Aprimatic remotes, if not we will need to add some more code here
                uint32_t apri_serial = instance->generic.serial;
                uint8_t apr1 = 0;
                for(uint16_t i = 1; i != 0b10000000000; i <<= 1) {
                    if(apri_serial & i) apr1++;
                }
                apri_serial &= 0b00001111111111;
                if(apr1 % 2 == 0) {
                    apri_serial |= 0b110000000000;
                }
                decrypt = btn << 28 | (apri_serial & 0xFFF) << 16 | instance->generic.cnt;
            } else if(
                (strcmp(instance->manufacture_name, "DTM_Neo") == 0) ||
                (strcmp(instance->manufacture_name, "FAAC_RC,XT") == 0) ||
                (strcmp(instance->manufacture_name, "Clemsa_Mutancode") == 0) ||
                (strcmp(instance->manufacture_name, "Came_Space") == 0) ||
                (strcmp(instance->manufacture_name, "Genius_Bravo") == 0) ||
                (strcmp(instance->manufacture_name, "GSN") == 0) ||
                (strcmp(instance->manufacture_name, "Rosh") == 0) ||
                (strcmp(instance->manufacture_name, "Rossi") == 0) ||
                (strcmp(instance->manufacture_name, "Pecinin") == 0) ||
                (strcmp(instance->manufacture_name, "Steelmate") == 0) ||
                (strcmp(instance->manufacture_name, "Cardin_S449") == 0) ||
                (strcmp(instance->manufacture_name, "Wisniowski") == 0) ||
                (strcmp(instance->manufacture_name, "Wisniowski2") == 0) ||
                (strcmp(instance->manufacture_name, "Wisniowski1Rv") == 0) ||
                (strcmp(instance->manufacture_name, "ATA_PTX4") == 0) ||
                (strcmp(instance->manufacture_name, "Fadini") == 0) ||
                (strcmp(instance->manufacture_name, "Seav") == 0)) {
                // DTM Neo, Came_Space uses 12bit serial -> simple learning
                // FAAC_RC,XT , Clemsa_Mutancode, Genius_Bravo, GSN 12bit serial -> normal learning
                // Rosh, Rossi, Pecinin -> 12bit serial - simple learning
                // Steelmate -> 12bit serial - normal learning
                // Cardin_S449 -> 12bit serial - normal learning
                // Wisniowski, Wisniowski2, Wisniowski1Rv -> 12bit serial - normal learning
                // ATA_PTX4 -> 12bit serial - normal learning
                // Fadini -> 12bit serial - simple learning
                // Seav -> 12bit serial - normal learning
                decrypt = btn << 28 | (instance->generic.serial & 0xFFF) << 16 |
                          instance->generic.cnt;
            } else if(
                (strcmp(instance->manufacture_name, "NICE_Smilo") == 0) ||
                (strcmp(instance->manufacture_name, "NICE_MHOUSE") == 0) ||
                (strcmp(instance->manufacture_name, "JCM_Tech") == 0) ||
                (strcmp(instance->manufacture_name, "Pujol_Vario") == 0) ||
                (strcmp(instance->manufacture_name, "Pujol") == 0) ||
                (strcmp(instance->manufacture_name, "Erreka") == 0)) {
                // Nice Smilo, MHouse, JCM, Pujol_Vario -> 8bit serial - simple learning
                // Pujol -> 8bit serial - special learning
                // Erreka -> 8bit serial - secure learning with seed
                decrypt = btn << 28 | (instance->generic.serial & 0xFF) << 16 |
                          instance->generic.cnt;
            } else if(
                (strcmp(instance->manufacture_name, "Beninca") == 0) ||
                (strcmp(instance->manufacture_name, "Merlin") == 0)) {
                decrypt = btn << 28 | (0x000) << 16 | instance->generic.cnt;
                // Beninca / Allmatic -> no serial - simple XOR
                // Merlin -> no serial - simple XOR
            } else if(strcmp(instance->manufacture_name, "Centurion") == 0) {
                decrypt = btn << 28 | (0x1CE) << 16 | instance->generic.cnt;
                // Centurion -> no serial in hop, uses fixed value 0x1CE - normal learning
            } else if(strcmp(instance->manufacture_name, "Monarch") == 0) {
                // Monarch -> no serial in hop, fixed discriminator - normal learning.
                // Value differs per remote, reuse the received one, seed holds it
                uint16_t monarch_disc = (uint16_t)instance->generic.seed & 0xFFF;
                if((monarch_disc != KEELOQ_MONARCH_DISCRIMINATOR_A) &&
                   (monarch_disc != KEELOQ_MONARCH_DISCRIMINATOR_B)) {
                    monarch_disc = KEELOQ_MONARCH_DISCRIMINATOR_A;
                }
                decrypt = btn << 28 | (uint32_t)monarch_disc << 16 | instance->generic.cnt;
            } else if(
                (strcmp(instance->manufacture_name, "Phantom_Hiland") == 0) ||
                (strcmp(instance->manufacture_name, "FAAC_FIX") == 0)) {
                // Phantom/Hiland and FAAC_FIX -> 10 bit serial in hop, top 2 disc bits from
                // seed - normal learning
                decrypt = btn << 28 |
                          (uint32_t)subghz_protocol_keeloq_phantom_hiland_disc(
                              instance->generic.serial, instance->generic.seed)
                              << 16 |
                          instance->generic.cnt;
            } else if(strcmp(instance->manufacture_name, "Stilmatic") == 0) {
                // Stilmatic (R-Tech, Grow Swing, etc.) -> 12 bit serial by default, with
                // received 12 bit discriminator preserved in seed for 8/10/12 bit rebrands -
                // normal learning
                decrypt = btn << 28 |
                          (uint32_t)subghz_protocol_keeloq_stilmatic_disc(
                              instance->generic.serial, instance->generic.seed)
                              << 16 |
                          instance->generic.cnt;
            } else if(strcmp(instance->manufacture_name, "KEY") == 0) {
                // KEY -> no serial in hop, uses fixed value 0x2FF - simple learning
                decrypt = btn << 28 | (KEELOQ_KEY_DISCRIMINATOR) << 16 | instance->generic.cnt;
            } else if(strcmp(instance->manufacture_name, "Dea_Mio") == 0) {
                // Dea_Mio -> 10 bit serial in hop below the OVR bits, which are taken from the
                // original remote when seed holds them - simple learning
                decrypt = btn << 28 |
                          (uint32_t)subghz_protocol_keeloq_dea_mio_disc(
                              instance->generic.serial, instance->generic.seed)
                              << 16 |
                          instance->generic.cnt;
            }
            // Old type selector fixage for compatibilitiy with old signal files
            uint8_t kl_type_en = instance->keystore->kl_type;
            for
                M_EACH(
                    manufacture_code,
                    *subghz_keystore_get_data(instance->keystore),
                    SubGhzKeyArray_t) {
                    res = strcmp(
                        furi_string_get_cstr(manufacture_code->name), instance->manufacture_name);
                    if(res == 0) {
                        switch(manufacture_code->type) {
                        case KEELOQ_LEARNING_SIMPLE:
                            //Simple Learning
                            hop = subghz_protocol_keeloq_common_encrypt(
                                decrypt, manufacture_code->key);
                            break;
                        case KEELOQ_LEARNING_NORMAL:
                            //Simple Learning
                            man = subghz_protocol_keeloq_common_normal_learning(
                                fix, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_SECURE:
                            //Secure Learning
                            man = subghz_protocol_keeloq_common_secure_learning(
                                fix, instance->generic.seed, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_MAGIC_XOR_TYPE_1:
                            //Magic XOR type-1 Learning
                            man = subghz_protocol_keeloq_common_magic_xor_type1_learning(
                                instance->generic.serial, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_1:
                            //Magic Serial Type 1 learning
                            man = subghz_protocol_keeloq_common_magic_serial_type1_learning(
                                fix, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_2:
                            //Magic Serial Type 2 learning
                            man = subghz_protocol_keeloq_common_magic_serial_type2_learning(
                                fix, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_3:
                            //Magic Serial Type 3 learning
                            man = subghz_protocol_keeloq_common_magic_serial_type3_learning(
                                instance->generic.serial, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_AERF:
                            man = subghz_protocol_keeloq_common_learning_aerf(
                                fix, manufacture_code->key);
                            /* The decoder undoes this with the round-limited variant, so the
                             * encoder has to use the matching limited encryption. */
                            hop = subghz_protocol_keeloq_common_encrypt_derived(
                                decrypt, man, KEELOQ_NL_EXTEND_LIMIT_AERF_ENC);
                            break;
                        case KEELOQ_LEARNING_JCM_GEN2:
                            man = subghz_protocol_keeloq_common_learning_jcm_gen2(
                                fix, (uint8_t)instance->generic.seed, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_STAGNOLI:
                            man = subghz_protocol_keeloq_common_learning_stagnoli(
                                fix, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_TELCOMA_TABLE_HI: {
                            uint32_t telcoma_table[4] = {0};
                            if(subghz_protocol_keeloq_common_get_telcoma_table(
                                   instance->keystore, telcoma_table)) {
                                man = subghz_protocol_keeloq_common_learning_telcoma_table(
                                    fix, telcoma_table);
                                hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            }
                            break;
                        }
                        case KEELOQ_LEARNING_ERREKA:
                            man = subghz_protocol_keeloq_common_learning_erreka(
                                fix, instance->generic.seed, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_PUJOL:
                            man = subghz_protocol_keeloq_common_learning_pujol(
                                fix, manufacture_code->key);
                            hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            break;
                        case KEELOQ_LEARNING_SIMPLE_JCM:
                            //Simple Learning 8 bit serial
                            decrypt = btn << 28 | (instance->generic.serial & 0xFF) << 16 |
                                      instance->generic.cnt;
                            hop = subghz_protocol_keeloq_common_encrypt(
                                decrypt, manufacture_code->key);
                            break;
                        case KEELOQ_LEARNING_UNKNOWN:
                            if(kl_type_en == 1) {
                                hop = subghz_protocol_keeloq_common_encrypt(
                                    decrypt, manufacture_code->key);
                            }
                            if(kl_type_en == 2) {
                                man = subghz_protocol_keeloq_common_normal_learning(
                                    fix, manufacture_code->key);
                                hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            }
                            if(kl_type_en == 3) {
                                man = subghz_protocol_keeloq_common_secure_learning(
                                    fix, instance->generic.seed, manufacture_code->key);
                                hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            }
                            if(kl_type_en == 4) {
                                man = subghz_protocol_keeloq_common_magic_xor_type1_learning(
                                    instance->generic.serial, manufacture_code->key);
                                hop = subghz_protocol_keeloq_common_encrypt(decrypt, man);
                            }
                            break;
                        }
                        break;
                    }
                }
        }
    }
    if(hop || (prog_mode == PROG_MODE_KEELOQ_DEA_MIO) || (prog_mode == PROG_MODE_KEELOQ_BFT) ||
       (prog_mode == PROG_MODE_KEELOQ_ERREKA)) {
        // If we have hop - we will save it to generic data var that will be used later in transmission
        uint64_t yek = (uint64_t)fix << 32 | hop;
        instance->generic.data =
            subghz_protocol_blocks_reverse_key(yek, instance->generic.data_count_bit);
    } // What should happen if seed = 0 in bft programming mode -> collapse of the universe I think :)
    return true; // Always return true
}

bool subghz_protocol_keeloq_create_data(
    void* context,
    FlipperFormat* flipper_format,
    uint32_t serial,
    uint8_t btn,
    uint16_t cnt,
    const char* manufacture_name,
    SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolEncoderKeeloq* instance = context;
    instance->generic.serial = serial;
    instance->generic.cnt = cnt;
    instance->manufacture_name = manufacture_name;
    instance->generic.data_count_bit = 64;
    if(subghz_protocol_keeloq_gen_data(instance, btn, false, true)) {
        return (
            subghz_block_generic_serialize(&instance->generic, flipper_format, preset) ==
            SubGhzProtocolStatusOk);
    }
    return false;
}

bool subghz_protocol_keeloq_seed_create_data(
    void* context,
    FlipperFormat* flipper_format,
    uint32_t serial,
    uint8_t btn,
    uint16_t cnt,
    uint32_t seed,
    const char* manufacture_name,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolEncoderKeeloq* instance = context;
    instance->generic.serial = serial;
    instance->generic.btn = btn;
    instance->generic.cnt = cnt;
    instance->generic.seed = seed;
    instance->manufacture_name = manufacture_name;
    instance->generic.data_count_bit = 64;
    // hehehehe
    if(subghz_protocol_keeloq_gen_data(instance, btn, false, true)) {
        return (
            subghz_block_generic_serialize(&instance->generic, flipper_format, preset) ==
            SubGhzProtocolStatusOk);
    }
    return false;
}

static void subghz_protocol_encoder_keeloq_upload_reserve(
    SubGhzProtocolEncoderKeeloq* instance,
    size_t size) {
    if(instance->upload_max >= size) {
        return;
    }
    free(instance->encoder.upload);
    instance->encoder.upload = malloc(size * sizeof(LevelDuration));
    instance->upload_max = size;
}

static size_t subghz_protocol_encoder_keeloq_encode_to_timings(
    SubGhzProtocolEncoderKeeloq* instance,
    uint8_t btn,
    bool counter_up,
    size_t index) {
    furi_assert(instance);
    furi_check(index + KEELOQ_UPLOAD_FRAME <= instance->upload_max);
    // Generate new key
    if(!subghz_protocol_keeloq_gen_data(instance, btn, counter_up, false)) {
        return 0;
    }

    // Superrollo GW60 (HCS361) has its own framing (Te=450, asymmetric preamble
    // Te/2Te, a 10*Te sync pulse, and a 67-bit frame = 64 payload + VLOW + 2-bit
    // CRC). Timings differ from KeeLoq's, so emit it explicitly.
    if(strcmp(instance->manufacture_name, "Superrollo") == 0) {
        const uint32_t t = 450;
        for(uint8_t i = 0; i < 9; i++) { // preamble: 9x (Te HIGH / 2Te LOW)
            instance->encoder.upload[index++] = level_duration_make(true, t);
            instance->encoder.upload[index++] = level_duration_make(false, t * 2);
        }
        instance->encoder.upload[index++] = level_duration_make(true, t * 10); // sync HIGH
        instance->encoder.upload[index++] = level_duration_make(false, t * 10); // sync LOW
        // 2-bit CRC over the 64 payload bits (LSB..MSB) plus VLOW(=1)
        uint64_t w0 = subghz_protocol_blocks_reverse_key(instance->generic.data, 64);
        uint8_t crc0 = 0, crc1 = 0;
        for(uint8_t i = 0; i < 65; i++) {
            uint8_t din = (i < 64) ? (uint8_t)((w0 >> i) & 1) : 1;
            uint8_t nc1 = crc0 ^ din;
            crc0 = (nc1 ^ crc1) & 1;
            crc1 = nc1 & 1;
        }
        // 64 data bits (MSB first) + VLOW + CRC0 + CRC1; PWM 1=Te/2Te, 0=2Te/Te
        for(uint8_t i = 67; i > 0; i--) {
            uint8_t bit = (i > 3)  ? bit_read(instance->generic.data, i - 4) :
                          (i == 3) ? 1 :
                          (i == 2) ? crc0 :
                                     crc1;
            instance->encoder.upload[index++] = level_duration_make(true, bit ? t : t * 2);
            instance->encoder.upload[index++] = level_duration_make(false, bit ? t * 2 : t);
        }
        instance->encoder.upload[index++] = level_duration_make(true, t); // trailing HIGH
        instance->encoder.upload[index++] = level_duration_make(false, t * 18); // guard
        return index;
    }

    // Te comes from the file (400 standard, 200 half rate), so a capture replays at the
    // rate it was received at.
    const uint32_t te_short = instance->te;
    const uint32_t te_long = instance->te * 2;

    uint32_t gap_duration = te_short * 40;
    if((strcmp(instance->manufacture_name, "Sommer") == 0)) {
        gap_duration = te_short * 29;
    }

    //Send header
    for(uint8_t i = 11; i > 0; i--) {
        instance->encoder.upload[index++] = level_duration_make(true, te_short);
        instance->encoder.upload[index++] = level_duration_make(false, te_short);
    }
    instance->encoder.upload[index++] = level_duration_make(true, te_short);
    instance->encoder.upload[index++] = level_duration_make(false, te_short * 10);

    //Send key data
    for(uint8_t i = instance->generic.data_count_bit; i > 0; i--) {
        if(bit_read(instance->generic.data, i - 1)) {
            //send bit 1
            instance->encoder.upload[index++] = level_duration_make(true, te_short);
            instance->encoder.upload[index++] = level_duration_make(false, te_long);
        } else {
            //send bit 0
            instance->encoder.upload[index++] = level_duration_make(true, te_long);
            instance->encoder.upload[index++] = level_duration_make(false, te_short);
        }
    }
    // +send 2 status bit
    instance->encoder.upload[index++] = level_duration_make(true, te_short);
    instance->encoder.upload[index++] = level_duration_make(false, te_long);
    // send end
    instance->encoder.upload[index++] = level_duration_make(true, te_short);
    instance->encoder.upload[index++] = level_duration_make(false, gap_duration);

    return index;
}

/**
 * Generating an upload from data.
 * @param instance Pointer to a SubGhzProtocolEncoderKeeloq instance
 * @return true On success
 */
static bool
    subghz_protocol_encoder_keeloq_get_upload(SubGhzProtocolEncoderKeeloq* instance, uint8_t btn) {
    furi_assert(instance);

    instance->encoder.size_upload = 0;
    size_t upindex = 0;

    // if we change counter/button in SignalSettings menu then we must bypass counter_modes, just gen and save signal file.
    if(subghz_block_generic_global.cnt_need_override ||
       subghz_block_generic_global.btn_need_override)
        bypass = true;

    // Create pack upload only if counter and button was not changed by SignalSettings menu
    if(keeloq_counter_mode_is_pack() && !bypass) {
        // The base counter is not advanced, so every press sends the same pack and pulls
        // the receiver back to the same place
        const KeeloqResyncPack* pack = keeloq_counter_mode_pack();
        const size_t frames = keeloq_resync_pack_frames(pack);
        furi_check(frames <= KEELOQ_UPLOAD_PACK_FRAMES);
        subghz_protocol_encoder_keeloq_upload_reserve(instance, frames * KEELOQ_UPLOAD_FRAME);
        const uint16_t base_cnt = (uint16_t)instance->generic.cnt;
        instance->encoder.repeat = 1;
        for(uint8_t i = 0; i < pack->count; i++) {
            instance->generic.cnt = pack->absolute ? pack->frames[i].offset :
                                                     (uint16_t)(base_cnt + pack->frames[i].offset);
            const uint8_t frame_btn = pack->frames[i].real_btn ? btn : (uint8_t)0x00;
            for(uint8_t r = 0; r < pack->frames[i].repeat; r++) {
                upindex = subghz_protocol_encoder_keeloq_encode_to_timings(
                    instance, frame_btn, false, upindex);
            }
        }
        // Restore base counter into the key written back to the file
        instance->generic.cnt = base_cnt;
        subghz_protocol_keeloq_gen_data(instance, btn, false, true);
        instance->encoder.size_upload = upindex;
        return true;
    } else {
        instance->encoder.repeat = 3;
        instance->encoder.size_upload =
            subghz_protocol_encoder_keeloq_encode_to_timings(instance, btn, true, upindex);
    }

    return true;
}

SubGhzProtocolStatus
    subghz_protocol_encoder_keeloq_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderKeeloq* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;
    do {
        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic,
            flipper_format,
            subghz_protocol_keeloq_const.min_count_bit_for_found);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }
        if(instance->generic.data_count_bit !=
           subghz_protocol_keeloq_const.min_count_bit_for_found) {
            FURI_LOG_E(TAG, "Wrong number of bits in key");
            break;
        }

        uint8_t seed_data[sizeof(uint32_t)] = {0};
        for(size_t i = 0; i < sizeof(uint32_t); i++) {
            seed_data[sizeof(uint32_t) - i - 1] = (instance->generic.seed >> i * 8) & 0xFF;
        }
        if(!flipper_format_read_hex(flipper_format, "Seed", seed_data, sizeof(uint32_t))) {
            FURI_LOG_D(TAG, "ENCODER: Missing Seed");
        }
        instance->generic.seed = seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 |
                                 seed_data[3];

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }
        // Read manufacturer from file
        if(flipper_format_read_string(
               flipper_format, "Manufacture", instance->manufacture_from_file)) {
            instance->manufacture_name = furi_string_get_cstr(instance->manufacture_from_file);
            instance->keystore->mfname = instance->manufacture_name;
            // Compatibility fixes for old names in user files
            if(strcmp(instance->manufacture_name, "Sommer(fsk476)") == 0) {
                instance->manufacture_name = "Sommer";
                instance->keystore->mfname = instance->manufacture_name;
                if(!flipper_format_rewind(flipper_format)) {
                    FURI_LOG_E(TAG, "Rewind error");
                    break;
                }
                if(!flipper_format_update_string_cstr(
                       flipper_format, "Manufacture", instance->manufacture_name)) {
                    FURI_LOG_E(TAG, "DECODER: Unable to fix Sommer manufacture name");
                    ret = SubGhzProtocolStatusError;
                    break;
                }
            }
        } else {
            FURI_LOG_D(TAG, "ENCODER: Missing Manufacture");
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }

        uint32_t tmp_te;
        instance->te = subghz_protocol_keeloq_const.te_short;
        if(flipper_format_read_uint32(flipper_format, "TE", &tmp_te, 1)) {
            instance->te = subghz_protocol_keeloq_te_sanitize(tmp_te);
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }

        uint32_t tmp_counter_mode;
        if(flipper_format_read_uint32(flipper_format, "CounterMode", &tmp_counter_mode, 1)) {
            keeloq_counter_mode = (uint8_t)tmp_counter_mode;
        } else {
            keeloq_counter_mode = 0;
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }

        subghz_protocol_keeloq_check_remote_controller(
            &instance->generic, instance->keystore, &instance->manufacture_name);

        // Optional value
        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);

        if(!subghz_protocol_encoder_keeloq_get_upload(instance, instance->generic.btn)) {
            ret = SubGhzProtocolStatusErrorEncoderGetUpload;
            break;
        }
        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            ret = SubGhzProtocolStatusErrorParserOthers;
            break;
        }
        uint8_t key_data[sizeof(uint64_t)] = {0};
        for(size_t i = 0; i < sizeof(uint64_t); i++) {
            key_data[sizeof(uint64_t) - i - 1] = (instance->generic.data >> (i * 8)) & 0xFF;
        }
        if(!flipper_format_update_hex(flipper_format, "Key", key_data, sizeof(uint64_t))) {
            FURI_LOG_E(TAG, "Unable to add Key");
            ret = SubGhzProtocolStatusErrorParserKey;
            break;
        }
        instance->encoder.front = 0; // reset before start
        instance->encoder.is_running = true;
    } while(false);

    return ret;
}

void subghz_protocol_encoder_keeloq_stop(void* context) {
    SubGhzProtocolEncoderKeeloq* instance = context;
    instance->encoder.is_running = false;
    instance->encoder.front = 0; // reset position
}

void* subghz_protocol_decoder_keeloq_alloc(SubGhzEnvironment* environment) {
    SubGhzProtocolDecoderKeeloq* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderKeeloq), &subghz_protocol_keeloq);
    instance->keystore = subghz_environment_get_keystore(environment);
    instance->manufacture_from_file = furi_string_alloc();
    instance->te = subghz_protocol_keeloq_const.te_short;

    subghz_custom_btn_set_prog_mode(PROG_MODE_OFF);
    return instance;
}

void subghz_protocol_decoder_keeloq_free(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderKeeloq* instance = context;
    subghz_protocol_keeloq_release_manufacture_name(
        instance->keystore, instance->manufacture_from_file);
    furi_string_free(instance->manufacture_from_file);

    free(instance);
}

void subghz_protocol_decoder_keeloq_reset(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderKeeloq* instance = context;
    instance->decoder.parser_step = KeeloqDecoderStepReset;
    // TODO
    instance->keystore->mfname = "";
    instance->keystore->kl_type = 0;
    // Reset seed?
    instance->generic.seed = 0;
    // Reset data and header count
    // TODO: Verify if its safe to reset generic here (tested fine, but there might be some edge cases?)
    instance->generic.data = 0;
    instance->header_count = 0;
    instance->te = subghz_protocol_keeloq_const.te_short;
}

void subghz_protocol_decoder_keeloq_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderKeeloq* instance = context;

    switch(instance->decoder.parser_step) {
    case KeeloqDecoderStepReset:
        // The preamble is accepted at either rate; which one it is gets decided by the
        // sync gap below, so a pulse in the band shared by 400+-180 and 200+-90 does not
        // have to be resolved here. The preamble alone never reports a frame.
        if((level) && ((DURATION_DIFF(duration, subghz_protocol_keeloq_const.te_short) <
                        subghz_protocol_keeloq_const.te_delta) ||
                       (DURATION_DIFF(duration, KEELOQ_TE_FAST) <
                        subghz_protocol_keeloq_te_delta(KEELOQ_TE_FAST)))) {
            instance->decoder.parser_step = KeeloqDecoderStepCheckPreambula;
            instance->header_count++;
        } else if(
            (level) && (instance->header_count > 2) &&
            (DURATION_DIFF(duration, subghz_protocol_keeloq_const.te_short * 10) <
             subghz_protocol_keeloq_const.te_delta * 10)) {
            // Superrollo GW60 (HCS361): 10*Te HIGH sync pulse before the sync gap
            instance->decoder.parser_step = KeeloqDecoderStepCheckPreambula;
        }
        break;
    case KeeloqDecoderStepCheckPreambula:
        if((!level) && ((DURATION_DIFF(duration, subghz_protocol_keeloq_const.te_short) <
                         subghz_protocol_keeloq_const.te_delta) ||
                        // Superrollo GW60 asymmetric preamble: LOW is 2*Te
                        (DURATION_DIFF(duration, subghz_protocol_keeloq_const.te_short * 2) <
                         subghz_protocol_keeloq_const.te_delta) ||
                        // half rate preamble LOW
                        (DURATION_DIFF(duration, KEELOQ_TE_FAST) <
                         subghz_protocol_keeloq_te_delta(KEELOQ_TE_FAST)))) {
            instance->decoder.parser_step = KeeloqDecoderStepReset;
            break;
        }
        if(instance->header_count > 2) {
            // Half rate first, on its own narrow band; otherwise the standard rate on
            // exactly the band it has always accepted.
            uint32_t te = 0;
            if(DURATION_DIFF(duration, KEELOQ_TE_FAST * 10) < KEELOQ_TE_FAST_GAP_DELTA) {
                // The gap is 10*Te by definition, so this measures the encoder's real Te
                // rather than assuming the nominal 200us.
                te = duration / 10;
            } else if(
                (duration >= KEELOQ_TE_STD_GAP_MIN) &&
                (duration < ((uint32_t)subghz_protocol_keeloq_const.te_short +
                             (uint32_t)subghz_protocol_keeloq_const.te_delta) *
                                10)) {
                te = subghz_protocol_keeloq_const.te_short;
            }
            if(te != 0) {
                // Found header
                instance->te = te;
                instance->decoder.parser_step = KeeloqDecoderStepSaveDuration;
                instance->decoder.decode_data = 0;
                instance->decoder.decode_count_bit = 0;
                break;
            }
        }
        instance->decoder.parser_step = KeeloqDecoderStepReset;
        instance->header_count = 0;
        break;
    case KeeloqDecoderStepSaveDuration:
        if(level) {
            instance->decoder.te_last = duration;
            instance->decoder.parser_step = KeeloqDecoderStepCheckDuration;
        }
        break;
    case KeeloqDecoderStepCheckDuration:
        if(!level) {
            const uint32_t te_delta = subghz_protocol_keeloq_te_delta(instance->te);
            const uint32_t period_delta = (instance->te == subghz_protocol_keeloq_const.te_short) ?
                                              (te_delta * 2) :
                                              ((te_delta * 3) / 2);
            if(duration >= (instance->te * 2 + te_delta)) {
                // Found end TX
                instance->decoder.parser_step = KeeloqDecoderStepReset;
                if((instance->decoder.decode_count_bit >=
                    subghz_protocol_keeloq_const.min_count_bit_for_found) &&
                   (instance->decoder.decode_count_bit <=
                    subghz_protocol_keeloq_const.min_count_bit_for_found + 3)) {
                    if(instance->generic.data != instance->decoder.decode_data) {
                        instance->generic.data = instance->decoder.decode_data;
                        instance->generic.data_count_bit =
                            subghz_protocol_keeloq_const.min_count_bit_for_found;
                        if(instance->base.callback)
                            instance->base.callback(&instance->base, instance->base.context);
                    }
                    instance->decoder.decode_data = 0;
                    instance->decoder.decode_count_bit = 0;
                    instance->header_count = 0;
                }
                break;
            } else if(
                (DURATION_DIFF(instance->decoder.te_last, instance->te) < te_delta) &&
                (DURATION_DIFF(duration, instance->te * 2) < te_delta * 2) &&
                (DURATION_DIFF(instance->decoder.te_last + duration, instance->te * 3) <
                 period_delta)) {
                if(instance->decoder.decode_count_bit <
                   subghz_protocol_keeloq_const.min_count_bit_for_found) {
                    subghz_protocol_blocks_add_bit(&instance->decoder, 1);
                } else {
                    instance->decoder.decode_count_bit++;
                }
                instance->decoder.parser_step = KeeloqDecoderStepSaveDuration;
            } else if(
                (DURATION_DIFF(instance->decoder.te_last, instance->te * 2) < te_delta * 2) &&
                (DURATION_DIFF(duration, instance->te) < te_delta) &&
                (DURATION_DIFF(instance->decoder.te_last + duration, instance->te * 3) <
                 period_delta)) {
                if(instance->decoder.decode_count_bit <
                   subghz_protocol_keeloq_const.min_count_bit_for_found) {
                    subghz_protocol_blocks_add_bit(&instance->decoder, 0);
                } else {
                    instance->decoder.decode_count_bit++;
                }
                instance->decoder.parser_step = KeeloqDecoderStepSaveDuration;
            } else {
                instance->decoder.parser_step = KeeloqDecoderStepReset;
                instance->header_count = 0;
            }
        } else {
            instance->decoder.parser_step = KeeloqDecoderStepReset;
            instance->header_count = 0;
        }
        break;
    }
}

/**
 * Validation of decrypt data.
 * @param instance Pointer to a SubGhzBlockGeneric instance
 * @param decrypt Decrypted data
 * @param btn Button number, 4 bit
 * @param end_serial decrement the last 10 bits of the serial number
 * @return true On success
 */
static inline bool subghz_protocol_keeloq_check_decrypt(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn,
    uint32_t end_serial) {
    furi_assert(instance);
    if((decrypt >> 28 == btn) && (((((uint16_t)(decrypt >> 16)) & 0xFF) == end_serial) ||
                                  ((((uint16_t)(decrypt >> 16)) & 0xFF) == 0))) {
        instance->cnt = decrypt & 0x0000FFFF;
        /*FURI_LOG_I(
            "KL",
            "decrypt: 0x%08lX, btn: %d, end_serial: 0x%03lX, cnt: %ld",
            decrypt,
            btn,
            end_serial,
            instance->cnt);*/
        return true;
    }
    return false;
}
// Centurion specific check
static inline bool subghz_protocol_keeloq_check_decrypt_centurion(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn) {
    furi_assert(instance);

    if((decrypt >> 28 == btn) && ((((uint16_t)(decrypt >> 16)) & 0x3FF) == 0x1CE)) {
        instance->cnt = decrypt & 0x0000FFFF;
        /*FURI_LOG_I(
            "KL",
            "decrypt: 0x%08lX, btn: %d, end_serial: 0x%03lX, cnt: %ld",
            decrypt,
            btn,
            end_serial,
            instance->cnt);*/
        return true;
    }
    return false;
}

// Monarch specific check
// Constant discriminator like Centurion, but one of two values - remember which one so
// the encoder can rebuild the same hop
static inline bool subghz_protocol_keeloq_check_decrypt_monarch(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn) {
    furi_assert(instance);

    uint16_t disc = ((uint16_t)(decrypt >> 16)) & 0xFFF;
    if((decrypt >> 28 == btn) &&
       ((disc == KEELOQ_MONARCH_DISCRIMINATOR_A) || (disc == KEELOQ_MONARCH_DISCRIMINATOR_B))) {
        instance->cnt = decrypt & 0x0000FFFF;
        instance->seed = disc;
        return true;
    }
    return false;
}

// Phantom/Hiland specific check - match the 10 serial bits of the discriminator and keep
// the whole field in seed, the top 2 bits are not derivable from the serial
static inline bool subghz_protocol_keeloq_check_decrypt_phantom_hiland(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn,
    uint32_t fix) {
    furi_assert(instance);

    uint16_t disc = ((uint16_t)(decrypt >> 16)) & KEELOQ_PHANTOM_HILAND_DISC_MASK;
    if((decrypt >> 28 == btn) && ((disc & KEELOQ_PHANTOM_HILAND_SERIAL_MASK) ==
                                  (uint16_t)(fix & KEELOQ_PHANTOM_HILAND_SERIAL_MASK))) {
        instance->cnt = decrypt & 0x0000FFFF;
        instance->seed = disc;
        return true;
    }
    return false;
}

// DEA Mio specific check - matches the same 8 serial bits the generic check does, so nothing
// that decoded before stops decoding, but keeps the whole discriminator in seed: the OVR bits
// above the serial are not derivable from it
static inline bool subghz_protocol_keeloq_check_decrypt_dea_mio(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn,
    uint16_t end_serial) {
    furi_assert(instance);

    uint16_t disc = ((uint16_t)(decrypt >> 16)) & KEELOQ_DEA_MIO_DISC_MASK;
    if((decrypt >> 28 == btn) &&
       ((disc & KEELOQ_DEA_MIO_MATCH_MASK) == (end_serial & KEELOQ_DEA_MIO_MATCH_MASK))) {
        instance->cnt = decrypt & 0x0000FFFF;
        instance->seed = disc;
        return true;
    }
    return false;
}

// Stilmatic specific check - matches the low 8 serial bits so 8-bit, 10-bit, and 12-bit
// rebrands all decode, and keeps the full 12-bit discriminator in seed
static inline bool subghz_protocol_keeloq_check_decrypt_stilmatic(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn,
    uint16_t end_serial) {
    furi_assert(instance);

    uint16_t disc = ((uint16_t)(decrypt >> 16)) & KEELOQ_STILMATIC_DISC_MASK;
    if((decrypt >> 28 == btn) &&
       ((disc & KEELOQ_STILMATIC_MATCH_MASK) == (end_serial & KEELOQ_STILMATIC_MATCH_MASK))) {
        instance->cnt = decrypt & 0x0000FFFF;
        instance->seed = disc;
        return true;
    }
    return false;
}

// KEY specific check - constant discriminator, same situation as Monarch
static inline bool subghz_protocol_keeloq_check_decrypt_key(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint8_t btn) {
    furi_assert(instance);

    if((decrypt >> 28 == btn) &&
       ((((uint16_t)(decrypt >> 16)) & 0xFFF) == KEELOQ_KEY_DISCRIMINATOR)) {
        instance->cnt = decrypt & 0x0000FFFF;
        return true;
    }
    return false;
}

// Pecinin specific check
static inline bool subghz_protocol_keeloq_check_decrypt_pecinin(
    SubGhzBlockGeneric* instance,
    uint32_t decrypt,
    uint32_t end_serial) {
    furi_assert(instance);
    if((((uint16_t)(decrypt >> 16)) & 0xFFF) == end_serial) {
        instance->cnt = decrypt & 0x0000FFFF;
        /*FURI_LOG_I(
            "KL",
            "decrypt: 0x%08lX, btn: %d, end_serial: 0x%03lX, cnt: %ld",
            decrypt,
            btn,
            end_serial,
            instance->cnt);*/
        return true;
    }
    return false;
}

/** 
 * Checking the accepted code against the database manafacture key
 * @param instance Pointer to a SubGhzBlockGeneric* instance
 * @param fix Fix part of the parcel
 * @param hop Hop encrypted part of the parcel
 * @param keystore Pointer to a SubGhzKeystore* instance
 * @param manufacture_name 
 * @return uint32_t decrypt data */

static uint32_t subghz_protocol_keeloq_check_remote_controller_selector(
    SubGhzBlockGeneric* instance,
    uint32_t fix,
    uint32_t hop,
    SubGhzKeystore* keystore,
    const char** manufacture_name) {
    // protocol HCS300 uses 10 bits in discriminator, HCS200 uses 8 bits, for backward compatibility, we are looking for the 8-bit pattern
    // HCS300 -> uint16_t end_serial = (uint16_t)(fix & 0x3FF);
    // HCS200 -> uint16_t end_serial = (uint16_t)(fix & 0xFF);

    uint16_t end_serial = (uint16_t)(fix & 0xFF);
    uint8_t btn = (uint8_t)(fix >> 28);
    uint32_t decrypt = 0;
    uint64_t man;
    bool mf_not_set = false;
    // TODO:
    // if(mfname == 0x0) {
    //     mfname = "";
    // }

    const char* mfname = keystore->mfname;

    if(strcmp(mfname, "Unknown") == 0) {
        return 0;
    } else if(strcmp(mfname, "") == 0) {
        mf_not_set = true;
    }
    for
        M_EACH(manufacture_code, *subghz_keystore_get_data(keystore), SubGhzKeyArray_t) {
            if(mf_not_set || (strcmp(furi_string_get_cstr(manufacture_code->name), mfname) == 0)) {
                switch(manufacture_code->type) {
                case KEELOQ_LEARNING_SIMPLE:
                    // Simple Learning
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, manufacture_code->key);
                    if((strcmp(furi_string_get_cstr(manufacture_code->name), "Pecinin") == 0)) {
                        if(subghz_protocol_keeloq_check_decrypt_pecinin(
                               instance, decrypt, (uint16_t)(fix & 0xFFF))) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            // Pecinin does not transmit button code in fix
                            instance->btn = decrypt >> 28;
                            return decrypt;
                        }
                    } else if((strcmp(furi_string_get_cstr(manufacture_code->name), "KEY") == 0)) {
                        if(subghz_protocol_keeloq_check_decrypt_key(instance, decrypt, btn)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    } else if((strcmp(furi_string_get_cstr(manufacture_code->name), "Dea_Mio") ==
                               0)) {
                        if(subghz_protocol_keeloq_check_decrypt_dea_mio(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    } else {
                        if(subghz_protocol_keeloq_check_decrypt(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    }
                    break;
                case KEELOQ_LEARNING_NORMAL:
                    // Normal Learning
                    // https://phreakerclub.com/forum/showpost.php?p=43557&postcount=37
                    man =
                        subghz_protocol_keeloq_common_normal_learning(fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if((strcmp(furi_string_get_cstr(manufacture_code->name), "Centurion") == 0)) {
                        if(subghz_protocol_keeloq_check_decrypt_centurion(instance, decrypt, btn)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    } else if((strcmp(furi_string_get_cstr(manufacture_code->name), "Monarch") ==
                               0)) {
                        if(subghz_protocol_keeloq_check_decrypt_monarch(instance, decrypt, btn)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    } else if(
                        (strcmp(furi_string_get_cstr(manufacture_code->name), "Phantom_Hiland") ==
                         0) ||
                        (strcmp(furi_string_get_cstr(manufacture_code->name), "FAAC_FIX") == 0)) {
                        if(subghz_protocol_keeloq_check_decrypt_phantom_hiland(
                               instance, decrypt, btn, fix)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    } else if((strcmp(furi_string_get_cstr(manufacture_code->name), "Stilmatic") ==
                               0)) {
                        if(subghz_protocol_keeloq_check_decrypt_stilmatic(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    } else {
                        if(subghz_protocol_keeloq_check_decrypt(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    }
                    break;
                case KEELOQ_LEARNING_SECURE:
                    bool reset_seed_back = false;
                    if((strcmp(furi_string_get_cstr(manufacture_code->name), "BFT") == 0)) {
                        // Try current seed from file if present
                        man = subghz_protocol_keeloq_common_secure_learning(
                            fix, instance->seed, manufacture_code->key);
                        decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                        if(subghz_protocol_keeloq_check_decrypt(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                        // Try seed from serial
                        //if(instance->seed == 0) {
                        instance->seed = (fix & 0xFFFFFFF);
                        reset_seed_back = true;
                        //}
                    }
                    // Try seed from serial or zero seed
                    man = subghz_protocol_keeloq_common_secure_learning(
                        fix, instance->seed, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    } else {
                        if(reset_seed_back) instance->seed = 0;
                        // Try with zero seed (some strange remotes have been reported to use 0 seed)
                        man = subghz_protocol_keeloq_common_secure_learning(
                            fix, instance->seed, manufacture_code->key);
                        decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                        if(subghz_protocol_keeloq_check_decrypt(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            return decrypt;
                        }
                    }
                    break;
                case KEELOQ_LEARNING_MAGIC_XOR_TYPE_1:
                    man = subghz_protocol_keeloq_common_magic_xor_type1_learning(
                        fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_1:
                    man = subghz_protocol_keeloq_common_magic_serial_type1_learning(
                        fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_2:
                    man = subghz_protocol_keeloq_common_magic_serial_type2_learning(
                        fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_MAGIC_SERIAL_TYPE_3:
                    man = subghz_protocol_keeloq_common_magic_serial_type3_learning(
                        fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_AERF:
                    man = subghz_protocol_keeloq_common_learning_aerf(fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt_derived(hop, man, 0x240u);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    decrypt = subghz_protocol_keeloq_common_decrypt_derived(hop, man, 0x210u);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_ERREKA:
                    man = subghz_protocol_keeloq_common_learning_erreka(
                        fix, instance->seed, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_PUJOL:
                    man = subghz_protocol_keeloq_common_learning_pujol(fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_SIMPLE_JCM:
                    // Simple Learning 8 bit serial
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, manufacture_code->key);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_JCM_GEN2:
                    // The second input byte is not carried in the packet, brute force it.
                    for(uint32_t jcm_seed = 0; jcm_seed < 0x100u; jcm_seed++) {
                        man = subghz_protocol_keeloq_common_learning_jcm_gen2(
                            fix, (uint8_t)jcm_seed, manufacture_code->key);
                        decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                        if(subghz_protocol_keeloq_check_decrypt(
                               instance, decrypt, btn, end_serial)) {
                            *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                            keystore->mfname = *manufacture_name;
                            instance->seed = jcm_seed;
                            return decrypt;
                        }
                    }
                    break;
                case KEELOQ_LEARNING_STAGNOLI:
                    man = subghz_protocol_keeloq_common_learning_stagnoli(
                        fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                case KEELOQ_LEARNING_TELCOMA_TABLE_HI: {
                    uint32_t telcoma_table[4] = {0};
                    if(!subghz_protocol_keeloq_common_get_telcoma_table(keystore, telcoma_table))
                        break;
                    man = subghz_protocol_keeloq_common_learning_telcoma_table(fix, telcoma_table);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        return decrypt;
                    }
                    break;
                }
                case KEELOQ_LEARNING_UNKNOWN:
                    // Simple Learning
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, manufacture_code->key);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 1;
                        return decrypt;
                    }

                    // Check for mirrored man
                    uint64_t man_rev = 0;
                    uint64_t man_rev_byte = 0;
                    for(uint8_t i = 0; i < 64; i += 8) {
                        man_rev_byte = (uint8_t)(manufacture_code->key >> i);
                        man_rev = man_rev | man_rev_byte << (56 - i);
                    }

                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man_rev);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 1;
                        return decrypt;
                    }

                    //###########################
                    // Normal Learning
                    // https://phreakerclub.com/forum/showpost.php?p=43557&postcount=37
                    man =
                        subghz_protocol_keeloq_common_normal_learning(fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 2;
                        return decrypt;
                    }

                    // Check for mirrored man
                    man = subghz_protocol_keeloq_common_normal_learning(fix, man_rev);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 2;
                        return decrypt;
                    }

                    // Secure Learning
                    man = subghz_protocol_keeloq_common_secure_learning(
                        fix, instance->seed, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 3;
                        return decrypt;
                    }

                    // Check for mirrored man
                    man = subghz_protocol_keeloq_common_secure_learning(
                        fix, instance->seed, man_rev);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 3;
                        return decrypt;
                    }

                    // Magic xor type1 learning
                    man = subghz_protocol_keeloq_common_magic_xor_type1_learning(
                        fix, manufacture_code->key);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 4;
                        return decrypt;
                    }

                    // Check for mirrored man
                    man = subghz_protocol_keeloq_common_magic_xor_type1_learning(fix, man_rev);
                    decrypt = subghz_protocol_keeloq_common_decrypt(hop, man);
                    if(subghz_protocol_keeloq_check_decrypt(instance, decrypt, btn, end_serial)) {
                        *manufacture_name = furi_string_get_cstr(manufacture_code->name);
                        keystore->mfname = *manufacture_name;
                        keystore->kl_type = 4;
                        return decrypt;
                    }

                    break;
                }
            }
        }

    // MF not found
    *manufacture_name = "Unknown";
    keystore->mfname = "Unknown";
    instance->cnt = 0;

    return 0;
}

static uint32_t subghz_protocol_keeloq_check_remote_controller(
    SubGhzBlockGeneric* instance,
    SubGhzKeystore* keystore,
    const char** manufacture_name) {
    // Reverse key, split FIX and HOP parts
    uint64_t key = subghz_protocol_blocks_reverse_key(instance->data, instance->data_count_bit);
    uint32_t key_fix = key >> 32;
    uint32_t key_hop = key & 0x00000000ffffffff;
    static uint16_t temp_counter = 0; // Be careful with prog_mode
    uint32_t resdecrypt = 0;

    // If we are in BFT / Aprimatic / Dea_Mio programming mode we will set previous remembered counter and skip mf keys check
    ProgMode prog_mode = subghz_custom_btn_get_prog_mode();
    if(prog_mode == PROG_MODE_OFF) {
        if(keystore->mfname == 0x0) {
            keystore->mfname = "";
        }
        if(*manufacture_name == 0x0) {
            *manufacture_name = "";
        }

        // Case when we have no mf name means that we are checking for the first time and we have to check all conditions
        if(strlen(keystore->mfname) < 1) {
            // Check key AN-Motors
            if((key_hop >> 24) == ((key_hop >> 16) & 0x00ff) &&
               (key_fix >> 28) == ((key_hop >> 12) & 0x0f) && (key_hop & 0xFFF) == 0x404) {
                *manufacture_name = "AN-Motors";
                keystore->mfname = *manufacture_name;
                instance->cnt = key_hop >> 16;
            } else if((key_hop & 0xFFF) == (0x000) && (key_fix >> 28) == ((key_hop >> 12) & 0x0f)) {
                *manufacture_name = "HCS101";
                keystore->mfname = *manufacture_name;
                instance->cnt = key_hop >> 16;
            } else {
                resdecrypt = subghz_protocol_keeloq_check_remote_controller_selector(
                    instance, key_fix, key_hop, keystore, manufacture_name);
            }
        } else {
            // If we have mfname and its one of AN-Motors or HCS101 we should preform only check for this system
            if(strcmp(keystore->mfname, "AN-Motors") == 0) {
                // Force key to AN-Motors
                *manufacture_name = "AN-Motors";
                keystore->mfname = *manufacture_name;
                instance->cnt = key_hop >> 16;
            } else if(strcmp(keystore->mfname, "HCS101") == 0) {
                // Force key to HCS101
                *manufacture_name = "HCS101";
                keystore->mfname = *manufacture_name;
                instance->cnt = key_hop >> 16;
            } else {
                // Else we have mfname that is not AN-Motors or HCS101 we should check it via default selector
                resdecrypt = subghz_protocol_keeloq_check_remote_controller_selector(
                    instance, key_fix, key_hop, keystore, manufacture_name);
            }
        }
        // Save original counter as temp counter in case of later usage of prog mode
        temp_counter = instance->cnt;

    } else if(prog_mode == PROG_MODE_KEELOQ_BFT) {
        // When we are in prog mode we should fix mfname and apply temp counter
        *manufacture_name = "BFT";
        keystore->mfname = *manufacture_name;
        instance->cnt = temp_counter;
    } else if(prog_mode == PROG_MODE_KEELOQ_APRIMATIC) {
        // When we are in prog mode we should fix mfname and apply temp counter
        *manufacture_name = "Aprimatic";
        keystore->mfname = *manufacture_name;
        instance->cnt = temp_counter;
    } else if(prog_mode == PROG_MODE_KEELOQ_DEA_MIO) {
        // When we are in prog mode we should fix mfname and apply temp counter
        *manufacture_name = "Dea_Mio";
        keystore->mfname = *manufacture_name;
        instance->cnt = temp_counter;
    } else if(prog_mode == PROG_MODE_KEELOQ_ERREKA) {
        // When we are in prog mode we should fix mfname and apply temp counter
        *manufacture_name = "Erreka";
        keystore->mfname = *manufacture_name;
        instance->cnt = temp_counter;
    } else {
        // Counter protection
        furi_crash("Unsupported Prog Mode");
    }

    // Get serial and button code from FIX part of the key
    instance->serial = key_fix & 0x0FFFFFFF;
    if(strcmp(*manufacture_name, "Pecinin") != 0) {
        instance->btn = key_fix >> 28;
    }

    // Save original button for later use
    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original(instance->btn);
    }
    // Set max custom buttons
    subghz_custom_btn_set_max(4);

    return resdecrypt;
}

SubGhzProtocolStatus subghz_protocol_decoder_keeloq_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolDecoderKeeloq* instance = context;

    SubGhzProtocolStatus res =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);

    subghz_protocol_keeloq_check_remote_controller(
        &instance->generic, instance->keystore, &instance->manufacture_name);

    // Monarch, Phantom/Hiland, FAAC_FIX, Dea_Mio and Stilmatic keep their discriminator in seed,
    // so it has to be saved like the BFT seed. Erreka needs its seed kept too, without it the
    // hops cannot be rebuilt.
    if((strcmp(instance->manufacture_name, "BFT") == 0) ||
       (strcmp(instance->manufacture_name, "Erreka") == 0) ||
       (strcmp(instance->manufacture_name, "Monarch") == 0) ||
       (strcmp(instance->manufacture_name, "Phantom_Hiland") == 0) ||
       (strcmp(instance->manufacture_name, "FAAC_FIX") == 0) ||
       (strcmp(instance->manufacture_name, "Dea_Mio") == 0) ||
       (strcmp(instance->manufacture_name, "Stilmatic") == 0)) {
        uint8_t seed_data[sizeof(uint32_t)] = {0};
        for(size_t i = 0; i < sizeof(uint32_t); i++) {
            seed_data[sizeof(uint32_t) - i - 1] = (instance->generic.seed >> i * 8) & 0xFF;
        }
        if((res == SubGhzProtocolStatusOk) &&
           !flipper_format_write_hex(flipper_format, "Seed", seed_data, sizeof(uint32_t))) {
            FURI_LOG_E(TAG, "DECODER Serialize: Unable to add Seed");
            res = SubGhzProtocolStatusError;
        }
        instance->generic.seed = seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 |
                                 seed_data[3];
    }

    if((res == SubGhzProtocolStatusOk) &&
       !flipper_format_write_string_cstr(
           flipper_format, "Manufacture", instance->manufacture_name)) {
        FURI_LOG_E(TAG, "DECODER Serialize: Unable to add manufacture name");
        res = SubGhzProtocolStatusError;
    }
    // Written only for the half rate, so standard captures keep the exact file layout they
    // have always had and stay readable by older builds.
    uint32_t te_nominal = subghz_protocol_keeloq_te_nominal(instance->te);
    if((res == SubGhzProtocolStatusOk) && (te_nominal != subghz_protocol_keeloq_const.te_short)) {
        if(!flipper_format_write_uint32(flipper_format, "TE", &te_nominal, 1)) {
            FURI_LOG_E(TAG, "DECODER Serialize: Unable to add TE");
            res = SubGhzProtocolStatusError;
        }
    }
    return res;
}

SubGhzProtocolStatus
    subghz_protocol_decoder_keeloq_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderKeeloq* instance = context;
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    do {
        if(SubGhzProtocolStatusOk !=
           subghz_block_generic_deserialize(&instance->generic, flipper_format)) {
            FURI_LOG_E(TAG, "Deserialize error");
            break;
        }
        if(instance->generic.data_count_bit !=
           subghz_protocol_keeloq_const.min_count_bit_for_found) {
            FURI_LOG_E(TAG, "Wrong number of bits in key");
            break;
        }

        uint8_t seed_data[sizeof(uint32_t)] = {0};
        for(size_t i = 0; i < sizeof(uint32_t); i++) {
            seed_data[sizeof(uint32_t) - i - 1] = (instance->generic.seed >> i * 8) & 0xFF;
        }
        if(!flipper_format_read_hex(flipper_format, "Seed", seed_data, sizeof(uint32_t))) {
            FURI_LOG_D(TAG, "DECODER: Missing Seed");
        }
        instance->generic.seed = seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 |
                                 seed_data[3];

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }
        // Read manufacturer from file
        if(flipper_format_read_string(
               flipper_format, "Manufacture", instance->manufacture_from_file)) {
            instance->manufacture_name = furi_string_get_cstr(instance->manufacture_from_file);
            instance->keystore->mfname = instance->manufacture_name;
            // Compatibility fixes for old names in user files
            if(strcmp(instance->manufacture_name, "Sommer(fsk476)") == 0) {
                instance->manufacture_name = "Sommer";
                instance->keystore->mfname = instance->manufacture_name;
                if(!flipper_format_rewind(flipper_format)) {
                    FURI_LOG_E(TAG, "Rewind error");
                    break;
                }
                if(!flipper_format_update_string_cstr(
                       flipper_format, "Manufacture", instance->manufacture_name)) {
                    FURI_LOG_E(TAG, "DECODER: Unable to fix Sommer manufacture name");
                    res = SubGhzProtocolStatusError;
                    break;
                }
            }
        } else {
            FURI_LOG_D(TAG, "DECODER: Missing Manufacture");
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }

        uint32_t tmp_te;
        instance->te = subghz_protocol_keeloq_const.te_short;
        if(flipper_format_read_uint32(flipper_format, "TE", &tmp_te, 1)) {
            instance->te = subghz_protocol_keeloq_te_sanitize(tmp_te);
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }

        uint32_t tmp_counter_mode;
        if(flipper_format_read_uint32(flipper_format, "CounterMode", &tmp_counter_mode, 1)) {
            keeloq_counter_mode = (uint8_t)tmp_counter_mode;
        } else {
            keeloq_counter_mode = 0;
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }

        res = SubGhzProtocolStatusOk;
    } while(false);

    return res;
}

static uint8_t subghz_protocol_keeloq_get_btn_code(uint8_t last_btn_code) {
    uint8_t custom_btn_id = subghz_custom_btn_get();
    uint8_t original_btn_code = subghz_custom_btn_get_original();
    uint8_t btn = original_btn_code;

    if(last_btn_code == 0) {
        last_btn_code = 0xA;
    }

    // Set custom button
    // Basic set | 0x1 | 0x2 | 0x4 | 0x8 | 0xA or Special Learning Code |
    if((custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) && (original_btn_code != 0)) {
        // Restore original button code
        btn = original_btn_code;
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_UP) {
        switch(original_btn_code) {
        case 0x1:
            btn = 0x2;
            break;
        case 0x2:
            btn = 0x1;
            break;
        case 0xA:
            btn = 0x1;
            break;
        case 0x4:
            btn = 0x1;
            break;
        case 0x8:
            btn = 0x1;
            break;
        case 0xF:
            btn = 0x1;
            break;
        case 0x9:
            btn = 0x2;
            break;
        case 0x6:
            btn = 0x2;
            break;

        default:
            btn = 0x1;
            break;
        }
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_DOWN) {
        switch(original_btn_code) {
        case 0x1:
            btn = 0x4;
            break;
        case 0x2:
            btn = 0x4;
            break;
        case 0xA:
            btn = 0x4;
            break;
        case 0x4:
            btn = last_btn_code;
            break;
        case 0x8:
            btn = 0x4;
            break;
        case 0xF:
            btn = 0x4;
            break;
        case 0x9:
            btn = 0x4;
            break;
        case 0x6:
            btn = 0x4;
            break;

        default:
            btn = 0x4;
            break;
        }
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_LEFT) {
        switch(original_btn_code) {
        case 0x1:
            btn = 0x8;
            break;
        case 0x2:
            btn = 0x8;
            break;
        case 0xA:
            btn = 0x8;
            break;
        case 0x4:
            btn = 0x8;
            break;
        case 0x8:
            btn = 0x2;
            break;
        case 0xF:
            btn = 0x8;
            break;
        case 0x9:
            btn = 0x6;
            break;
        case 0x6:
            btn = 0x9;
            break;

        default:
            btn = 0x8;
            break;
        }
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_RIGHT) {
        switch(original_btn_code) {
        case 0x1:
            btn = last_btn_code;
            break;
        case 0x2:
            btn = last_btn_code;
            break;
        case 0xA:
            btn = 0x2;
            break;
        case 0x4:
            btn = 0x2;
            break;
        case 0x8:
            btn = last_btn_code;
            break;
        case 0xF:
            btn = 0x2;
            break;
        case 0x9:
            btn = last_btn_code;
            break;
        case 0x6:
            btn = last_btn_code;
            break;

        default:
            btn = last_btn_code;
            break;
        }
    }

    return btn;
}

void subghz_protocol_decoder_keeloq_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderKeeloq* instance = context;

    uint32_t hopdecrypt = 0;
    // Try to get decrypt for display if mf is known, if not it will be 0 and display will be without decrypt part since it might come already decrypted like in HCS101 or AN-Motors
    // Or we might have Unknown MF
    hopdecrypt = subghz_protocol_keeloq_check_remote_controller(
        &instance->generic, instance->keystore, &instance->manufacture_name);

    uint32_t code_found_hi = instance->generic.data >> 32;
    uint32_t code_found_lo = instance->generic.data & 0x00000000ffffffff;

    uint64_t code_found_reverse = subghz_protocol_blocks_reverse_key(
        instance->generic.data, instance->generic.data_count_bit);
    uint32_t code_found_reverse_hi = code_found_reverse >> 32;
    uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000ffffffff;

    // Allow button edit
    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 4;

    const char* bit_suffix =
        (subghz_protocol_keeloq_te_nominal(instance->te) == KEELOQ_TE_FAST) ? "b HR" : "bit";

    if(strcmp(instance->manufacture_name, "AN-Motors") == 0) {
        // No counter only pseudo counter
        subghz_block_generic_global.cnt_is_available = false;
        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX PsCn:%04lX\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            bit_suffix,
            code_found_hi,
            code_found_lo,
            code_found_reverse_hi,
            instance->generic.cnt,
            code_found_reverse_lo,
            instance->generic.btn,
            instance->manufacture_name);
    } else if(strcmp(instance->manufacture_name, "HCS101") == 0) {
        // Counter is present but not encrypted
        subghz_block_generic_global.cnt_is_available = true;
        subghz_block_generic_global.cnt_length_bit = 16;
        subghz_block_generic_global.current_cnt = instance->generic.cnt;
        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX    Cnt:%04lX\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            bit_suffix,
            code_found_hi,
            code_found_lo,
            code_found_reverse_hi,
            instance->generic.cnt,
            code_found_reverse_lo,
            instance->generic.btn,
            instance->manufacture_name);
    } else if(
        (strcmp(instance->manufacture_name, "BFT") == 0) ||
        (strcmp(instance->manufacture_name, "Erreka") == 0)) {
        // Allow counter edit
        subghz_block_generic_global.cnt_is_available = true;
        subghz_block_generic_global.cnt_length_bit = 16;
        subghz_block_generic_global.current_cnt = instance->generic.cnt;

        ProgMode prog_mode = subghz_custom_btn_get_prog_mode();
        if((prog_mode == PROG_MODE_KEELOQ_BFT) || (prog_mode == PROG_MODE_KEELOQ_ERREKA)) {
            furi_string_cat_printf(
                output,
                "%s %d%s\r\n"
                "Key:%08lX%08lX\r\n"
                "Fix:0x%08lX    Cnt:%04lX\r\n"
                "Hop:0x%08lX    Btn:%01X\r\n"
                "MF:%s PRG Sd:%08lX",
                instance->generic.protocol_name,
                instance->generic.data_count_bit,
                bit_suffix,
                code_found_hi,
                code_found_lo,
                code_found_reverse_hi,
                instance->generic.cnt,
                code_found_reverse_lo,
                instance->generic.btn,
                instance->manufacture_name,
                instance->generic.seed);
        } else {
            furi_string_cat_printf(
                output,
                "%s %d%s\r\n"
                "Key:%08lX%08lX\r\n"
                "Fix:0x%08lX    Cnt:%04lX\r\n"
                "Hop:0x%08lX    Btn:%01X\r\n"
                "MF:%s Sd:%08lX",
                instance->generic.protocol_name,
                instance->generic.data_count_bit,
                bit_suffix,
                code_found_hi,
                code_found_lo,
                code_found_reverse_hi,
                instance->generic.cnt,
                hopdecrypt,
                instance->generic.btn,
                instance->manufacture_name,
                instance->generic.seed);
        }
    } else if(
        (strcmp(instance->manufacture_name, "Phantom_Hiland") == 0) ||
        (strcmp(instance->manufacture_name, "FAAC_FIX") == 0) ||
        (strcmp(instance->manufacture_name, "Dea_Mio") == 0) ||
        (strcmp(instance->manufacture_name, "Stilmatic") == 0)) {
        // Ds: the 12-bit discriminator preserved in seed
        subghz_block_generic_global.cnt_is_available = true;
        subghz_block_generic_global.cnt_length_bit = 16;
        subghz_block_generic_global.current_cnt = instance->generic.cnt;
        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX    Cnt:%04lX\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s Ds:%03lX",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            bit_suffix,
            code_found_hi,
            code_found_lo,
            code_found_reverse_hi,
            instance->generic.cnt,
            hopdecrypt,
            instance->generic.btn,
            instance->manufacture_name,
            instance->generic.seed);
    } else if(strcmp(instance->manufacture_name, "Unknown") == 0) {
        // No counter info with unknown MF
        instance->generic.cnt = 0x0;
        subghz_block_generic_global.cnt_is_available = false;
        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX    Cnt:????\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            bit_suffix,
            code_found_hi,
            code_found_lo,
            code_found_reverse_hi,
            code_found_reverse_lo,
            instance->generic.btn,
            instance->manufacture_name);
    } else {
        // All other known MF with counter info, allow counter edit
        subghz_block_generic_global.cnt_is_available = true;
        subghz_block_generic_global.cnt_length_bit = 16;
        subghz_block_generic_global.current_cnt = instance->generic.cnt;
        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX    Cnt:%04lX\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            bit_suffix,
            code_found_hi,
            code_found_lo,
            code_found_reverse_hi,
            instance->generic.cnt,
            hopdecrypt,
            instance->generic.btn,
            instance->manufacture_name);
    }
}
