#include "came_twee.h"
#include <lib/toolbox/manchester_decoder.h>
#include <lib/toolbox/manchester_encoder.h>
#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"
#include "../blocks/custom_btn_i.h"
#include "common.h"

/*
 * Help
 * https://phreakerclub.com/forum/showthread.php?t=635&highlight=came+twin
 *
 */

#define TAG "SubGhzProtocolCameTwee"

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c%c"
#define CNT_TO_DIP(dip)                                                                     \
    (dip & 0x0200 ? '1' : '0'), (dip & 0x0100 ? '1' : '0'), (dip & 0x0080 ? '1' : '0'),     \
        (dip & 0x0040 ? '1' : '0'), (dip & 0x0020 ? '1' : '0'), (dip & 0x0010 ? '1' : '0'), \
        (dip & 0x0008 ? '1' : '0'), (dip & 0x0004 ? '1' : '0'), (dip & 0x0002 ? '1' : '0'), \
        (dip & 0x0001 ? '1' : '0')

/**
 * Top 22 bits of every Came Twee frame, carried by all 15 parcels listed on
 * subghz_protocol_came_twee_remote_controller and by every frame of every capture to hand.
 *
 * Checked before a 54 bit frame is reported. Without it the only test is the bit count, and
 * te_delta is half of te_short here, so a wide enough Manchester-ish signal from another
 * protocol lands on 54 bits now and then and is announced as a Came Twee remote - BelGate did
 * exactly that, 129 times across four captures.
 */
#define CAME_TWEE_FRAME_PREFIX      0x3FFF72UL
#define CAME_TWEE_FRAME_PREFIX_MASK 0x3FFFFFUL
#define CAME_TWEE_FRAME_PREFIX_SH   32
#define CAME_TWEE_MIN_BITS          46
#define CAME_TWEE_MAX_BITS          56
#define CAME_TWEE_MAX_TRAIL_BITS    2
#define CAME_TWEE_PARCEL_COUNT      15
#define CAME_TWEE_MIN_PARCELS       4
#define CAME_TWEE_BTN_MASK          0x0FU
#define CAME_TWEE_BTN_SHIFT         4U
#define CAME_TWEE_CH_MASK           0x3FFFFUL

// Known full 18-bit channel banks (bits 17..0 of decrypted serial, low 4 bits always 0).
// Each bank lists all buttons captured from a physical remote sharing a DIP Key Code.
static const uint32_t came_twee_ch_bank_3btn[] = {
    0x36000UL,
    0x18050UL,
    0x33A00UL,
};

// CAME TW4EE (4-button) capture channel bank: Btn 1..4
static const uint32_t came_twee_ch_bank_tw4ee[] = {
    0x30F00UL,
    0x30F50UL,
    0x241E0UL,
    0x241F0UL,
};

static uint32_t came_twee_orig_serial = 0;
static bool came_twee_orig_valid = false;
static bool came_twee_temp_active = false;

/** 
 * Rainbow table Came Twee (parcels 0x0..0xF).
 * Real TW4EE remotes emit 0xF (0xFFFFFFFF) on the first frame after reset, then loop 0xE..0x0.
 */
static const uint32_t came_twee_magic_numbers_xor[16] = {
    0x0E0E0E00,
    0x1D1D1D11,
    0x2C2C2C22,
    0x3B3B3B33,
    0x4A4A4A44,
    0x59595955,
    0x68686866,
    0x77777777,
    0x86868688,
    0x95959599,
    0xA4A4A4AA,
    0xB3B3B3BB,
    0xC2C2C2CC,
    0xD1D1D1DD,
    0xE0E0E0EE,
    0xFFFFFFFF,
};

static const SubGhzBlockConst subghz_protocol_came_twee_const = {
    .te_short = 500,
    .te_long = 1000,
    .te_delta = 250,
    .min_count_bit_for_found = 54,
};

struct SubGhzProtocolDecoderCameTwee {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;
    ManchesterState manchester_saved_state;
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderCameTwee);

struct SubGhzProtocolEncoderCameTwee {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;
    uint16_t min_front;
    bool min_reached;
    bool stop_on_release;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderCameTwee);

typedef enum {
    CameTweeDecoderStepReset = 0,
    CameTweeDecoderStepDecoderData,
} CameTweeDecoderStep;

static uint8_t subghz_protocol_decoder_came_twee_get_hash_data(void* context);

const SubGhzProtocolDecoder subghz_protocol_came_twee_decoder = {
    .alloc = subghz_protocol_decoder_came_twee_alloc,
    .free = subghz_protocol_decoder_common_free,

    .feed = subghz_protocol_decoder_came_twee_feed,
    .reset = subghz_protocol_decoder_came_twee_reset,

    .get_hash_data = subghz_protocol_decoder_came_twee_get_hash_data,
    .serialize = subghz_protocol_decoder_common_serialize,
    .deserialize = subghz_protocol_decoder_came_twee_deserialize,
    .get_string = subghz_protocol_decoder_came_twee_get_string,
};

static LevelDuration subghz_protocol_encoder_came_twee_yield(void* context);

const SubGhzProtocolEncoder subghz_protocol_came_twee_encoder = {
    .alloc = subghz_protocol_encoder_came_twee_alloc,
    .free = subghz_protocol_encoder_common_free,

    .deserialize = subghz_protocol_encoder_came_twee_deserialize,
    .stop = subghz_protocol_encoder_came_twee_stop,
    .yield = subghz_protocol_encoder_came_twee_yield,
};

const SubGhzProtocol subghz_protocol_came_twee = {
    .name = SUBGHZ_PROTOCOL_CAME_TWEE_NAME,
    .type = SubGhzProtocolTypeStatic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_FM |
            SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save |
            SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_came_twee_decoder,
    .encoder = &subghz_protocol_came_twee_encoder,
};

void* subghz_protocol_encoder_came_twee_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    return subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderCameTwee), &subghz_protocol_came_twee, 1, 1536); // 1308
}

static LevelDuration
    subghz_protocol_encoder_came_twee_add_duration_to_upload(ManchesterEncoderResult result) {
    LevelDuration data = {.duration = 0, .level = 0};
    switch(result) {
    case ManchesterEncoderResultShortLow:
        data.duration = subghz_protocol_came_twee_const.te_short;
        data.level = false;
        break;
    case ManchesterEncoderResultLongLow:
        data.duration = subghz_protocol_came_twee_const.te_long;
        data.level = false;
        break;
    case ManchesterEncoderResultLongHigh:
        data.duration = subghz_protocol_came_twee_const.te_long;
        data.level = true;
        break;
    case ManchesterEncoderResultShortHigh:
        data.duration = subghz_protocol_came_twee_const.te_short;
        data.level = true;
        break;

    default:
        furi_crash("SubGhz: ManchesterEncoderResult is incorrect.");
        break;
    }
    return level_duration_make(data.level, data.duration);
}

/**
 * Generating an upload from data.
 * @param instance Pointer to a SubGhzProtocolEncoderCameTwee instance
 */
static void subghz_protocol_encoder_came_twee_get_upload(SubGhzProtocolEncoderCameTwee* instance) {
    furi_assert(instance);
    size_t index = 0;

    ManchesterEncoderState enc_state;
    manchester_encoder_reset(&enc_state);
    ManchesterEncoderResult result;

    uint64_t temp_parcel = 0x003FFF7200000000; //parcel mask

    for(int i = CAME_TWEE_PARCEL_COUNT - 1; i >= 0; i--) {
        temp_parcel = (temp_parcel & 0xFFFFFFFF00000000) |
                      (instance->generic.serial ^ came_twee_magic_numbers_xor[i]);

        for(uint8_t i = instance->generic.data_count_bit; i > 0; i--) {
            if(!manchester_encoder_advance(&enc_state, !bit_read(temp_parcel, i - 1), &result)) {
                instance->encoder.upload[index++] =
                    subghz_protocol_encoder_came_twee_add_duration_to_upload(result);
                manchester_encoder_advance(&enc_state, !bit_read(temp_parcel, i - 1), &result);
            }
            instance->encoder.upload[index++] =
                subghz_protocol_encoder_came_twee_add_duration_to_upload(result);
        }
        instance->encoder.upload[index] = subghz_protocol_encoder_came_twee_add_duration_to_upload(
            manchester_encoder_finish(&enc_state));
        if(level_duration_get_level(instance->encoder.upload[index])) {
            index++;
        }
        instance->encoder.upload[index++] =
            level_duration_make(false, (uint32_t)subghz_protocol_came_twee_const.te_long * 51);
        if(i == (CAME_TWEE_PARCEL_COUNT - CAME_TWEE_MIN_PARCELS)) {
            instance->min_front = (uint16_t)index;
        }
    }
    instance->encoder.size_upload = index;
}

static LevelDuration subghz_protocol_encoder_came_twee_yield(void* context) {
    SubGhzProtocolEncoderCameTwee* instance = context;

    // Original CAME TWEE remotes loop 0xE..0x0 while held and cut off on release instead of
    // finishing the whole 15-parcel (~1.58 s) pack, with at least 4 full parcels (~424 ms)
    // on a quick tap so async TX DMA prefill never cuts off mid-3rd parcel (2.9 parcels).
    // Keep full-pack transmission when endless_tx was never active (CLI / one-shot TX).
    if(subghz_block_generic_global.endless_tx) {
        instance->stop_on_release = true;
    } else if(instance->stop_on_release && instance->min_reached) {
        instance->encoder.is_running = false;
        return level_duration_reset();
    }

    if(instance->encoder.repeat == 0 || !instance->encoder.is_running) {
        instance->encoder.is_running = false;
        return level_duration_reset();
    }

    LevelDuration ret = instance->encoder.upload[instance->encoder.front];

    if(++instance->encoder.front >= instance->min_front) {
        instance->min_reached = true;
    }
    if(instance->encoder.front == instance->encoder.size_upload) {
        if(!subghz_block_generic_global.endless_tx) instance->encoder.repeat--;
        instance->encoder.front = 0;
    }

    return ret;
}

static const uint32_t* subghz_protocol_came_twee_find_bank(uint32_t low18, size_t* size_out) {
    for(size_t i = 0; i < COUNT_OF(came_twee_ch_bank_3btn); i++) {
        if(came_twee_ch_bank_3btn[i] == low18) {
            *size_out = COUNT_OF(came_twee_ch_bank_3btn);
            return came_twee_ch_bank_3btn;
        }
    }
    for(size_t i = 0; i < COUNT_OF(came_twee_ch_bank_tw4ee); i++) {
        if(came_twee_ch_bank_tw4ee[i] == low18) {
            *size_out = COUNT_OF(came_twee_ch_bank_tw4ee);
            return came_twee_ch_bank_tw4ee;
        }
    }
    *size_out = 0;
    return NULL;
}

static uint8_t subghz_protocol_came_twee_get_max_btns(uint32_t orig_low18) {
    size_t bank_size = 0;
    if(subghz_protocol_came_twee_find_bank(orig_low18, &bank_size) != NULL) {
        return (uint8_t)(bank_size - 1U);
    }
    return 4U;
}

/** 
 * Analysis of received data
 * @param instance Pointer to a SubGhzBlockGeneric* instance
 */
static void subghz_protocol_came_twee_remote_controller(SubGhzBlockGeneric* instance) {
    /*      Came Twee 54 bit, rolling code 15 parcels with
    *       a decreasing counter from 0xE to 0x0 (0xF on first frame after reset)
    *       with originally coded dip switches on the console 10 bit code
    * 
    *  0x003FFF72E04A6FEE
    *  0x003FFF72D17B5EDD
    *  0x003FFF72C2684DCC
    *  0x003FFF72B3193CBB
    *  0x003FFF72A40E2BAA
    *  0x003FFF72953F1A99
    *  0x003FFF72862C0988
    *  0x003FFF7277DDF877
    *  0x003FFF7268C2E766
    *  0x003FFF7259F3D655
    *  0x003FFF724AE0C544
    *  0x003FFF723B91B433
    *  0x003FFF722C86A322
    *  0x003FFF721DB79211
    *  0x003FFF720EA48100
    * 
    *   decryption
    * the last 32 bits, do XOR by the desired number:
    *   bits 31..28 = 0
    *   bits 27..18 = 10-bit DIP Key Code (bit-reversed)
    *   bits 17..4  = 14-bit channel code (Ch), low nibble bits 7..4 = 4-bit button code (Btn)
    *   bits 3..0   = 0 (parcel XOR counter slot)
    * 
    * Example
    * Step 1. 0x003FFF721DB79211        => 0x1DB79211
    * Step 2. 0x1DB79211 xor 0x1D1D1D11 => 0x00AA8F00
    * Step 3. 0x00AA8F00 >> 18          => 0x002A (b101010 -> rev10 b0101010000 DIP)
    * Step 4. (0x00AA8F00 >> 4) & 0x3FFF => 0x28F0 (Ch), low nibble 0x0 (Btn)
    */

    uint8_t cnt_parcel = (uint8_t)(instance->data & 0xFU);
    uint32_t data = (uint32_t)(instance->data & 0x0FFFFFFFFUL);

    data = (data ^ came_twee_magic_numbers_xor[cnt_parcel]);
    instance->serial = data;
    instance->btn = (data >> CAME_TWEE_BTN_SHIFT) & CAME_TWEE_BTN_MASK;
    data = (uint16_t)subghz_protocol_blocks_reverse_key(data >> 18, 16);
    instance->cnt = data >> 6;
}

static inline uint8_t subghz_protocol_came_twee_orig_btn_tag(uint8_t btn) {
    // 0 means "unset" in custom_btn; map 0x0 -> 0x10 and keep 0x1..0xF as-is for UI display.
    return (btn == 0U) ? 0x10U : btn;
}

static void subghz_protocol_came_twee_sync_orig(uint32_t serial, uint8_t btn) {
    // Latch the saved signal on fresh load (after subghz_custom_btns_reset) or whenever idle
    // on OK without an active arrow override, never from background RX hash callbacks.
    if((subghz_custom_btn_get_original() == 0) || !came_twee_orig_valid ||
       (!came_twee_temp_active && (subghz_custom_btn_get() == SUBGHZ_CUSTOM_BTN_OK))) {
        came_twee_orig_serial = serial;
        came_twee_orig_valid = true;
        came_twee_temp_active = false;
        subghz_custom_btn_set_original(subghz_protocol_came_twee_orig_btn_tag(btn));
    }
    subghz_custom_btn_set_max(
        subghz_protocol_came_twee_get_max_btns(came_twee_orig_serial & CAME_TWEE_CH_MASK));
}

static uint8_t subghz_protocol_came_twee_get_generic_btn(uint8_t orig_btn, uint8_t custom_btn_id) {
    if(custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) {
        return orig_btn;
    }

    static const uint8_t candidates_default[] = {0x0U, 0x5U, 0xAU, 0xFU, 0xDU};
    static const uint8_t candidates_adf[] = {0xAU, 0xDU, 0xFU, 0x0U, 0x5U};

    const uint8_t* list = candidates_default;
    size_t list_len = COUNT_OF(candidates_default);
    if((orig_btn == 0xAU) || (orig_btn == 0xDU)) {
        list = candidates_adf;
        list_len = COUNT_OF(candidates_adf);
    }

    uint8_t slot = 0;
    for(size_t i = 0; i < list_len; i++) {
        if(list[i] == orig_btn) {
            continue;
        }
        slot++;
        if(slot == custom_btn_id) {
            return list[i];
        }
    }
    return orig_btn;
}

static uint32_t subghz_protocol_came_twee_get_custom_low18(uint32_t orig_low18) {
    const uint8_t custom_btn_id = subghz_custom_btn_get();
    if(custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) {
        return orig_low18;
    }

    size_t bank_size = 0;
    const uint32_t* bank = subghz_protocol_came_twee_find_bank(orig_low18, &bank_size);
    if(bank != NULL) {
        uint8_t slot = 0;
        for(size_t i = 0; i < bank_size; i++) {
            if(bank[i] == orig_low18) {
                continue;
            }
            slot++;
            if(slot == custom_btn_id) {
                return bank[i];
            }
        }
        return orig_low18;
    }

    const uint8_t orig_btn = (uint8_t)((orig_low18 >> CAME_TWEE_BTN_SHIFT) & CAME_TWEE_BTN_MASK);
    const uint8_t target_btn = subghz_protocol_came_twee_get_generic_btn(orig_btn, custom_btn_id);
    return (orig_low18 & ~((uint32_t)CAME_TWEE_BTN_MASK << CAME_TWEE_BTN_SHIFT)) |
           ((uint32_t)target_btn << CAME_TWEE_BTN_SHIFT);
}

static uint32_t subghz_protocol_came_twee_apply_override_btn(uint32_t serial, uint8_t btn) {
    const uint32_t low18 = serial & CAME_TWEE_CH_MASK;
    if(((low18 >> CAME_TWEE_BTN_SHIFT) & CAME_TWEE_BTN_MASK) == btn) {
        return serial;
    }
    size_t bank_size = 0;
    const uint32_t* bank = subghz_protocol_came_twee_find_bank(low18, &bank_size);
    if(bank != NULL) {
        for(size_t i = 0; i < bank_size; i++) {
            if(((bank[i] >> CAME_TWEE_BTN_SHIFT) & CAME_TWEE_BTN_MASK) == btn) {
                return (serial & ~CAME_TWEE_CH_MASK) | bank[i];
            }
        }
    }
    return (serial & ~((uint32_t)CAME_TWEE_BTN_MASK << CAME_TWEE_BTN_SHIFT)) |
           ((uint32_t)(btn & CAME_TWEE_BTN_MASK) << CAME_TWEE_BTN_SHIFT);
}

SubGhzProtocolStatus
    subghz_protocol_encoder_came_twee_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderCameTwee* instance = context;
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    do {
        res = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic,
            flipper_format,
            subghz_protocol_came_twee_const.min_count_bit_for_found);
        if(res != SubGhzProtocolStatusOk) {
            break;
        }
        // Optional value
        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);

        subghz_protocol_came_twee_remote_controller(&instance->generic);

        uint32_t target_serial = instance->generic.serial;
        uint8_t override_btn = instance->generic.btn;
        const bool btn_changed = subghz_block_generic_global_button_override_get(&override_btn);
        if(btn_changed) {
            override_btn &= CAME_TWEE_BTN_MASK;
            const uint32_t base_serial = (came_twee_orig_valid && came_twee_temp_active) ?
                                             came_twee_orig_serial :
                                             instance->generic.serial;
            target_serial =
                subghz_protocol_came_twee_apply_override_btn(base_serial, override_btn);
            came_twee_orig_serial = target_serial;
            came_twee_orig_valid = true;
            came_twee_temp_active = false;
            subghz_custom_btn_set_original(subghz_protocol_came_twee_orig_btn_tag(override_btn));
            subghz_custom_btn_set_max(
                subghz_protocol_came_twee_get_max_btns(target_serial & CAME_TWEE_CH_MASK));
            FURI_LOG_D(TAG, "Button changed to 0x%X", override_btn);
        } else {
            subghz_protocol_came_twee_sync_orig(instance->generic.serial, instance->generic.btn);
            const uint8_t custom_btn_id = subghz_custom_btn_get();
            if(custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) {
                target_serial = came_twee_orig_serial;
                came_twee_temp_active = false;
            } else {
                const uint32_t orig_low18 = came_twee_orig_serial & CAME_TWEE_CH_MASK;
                const uint32_t target_low18 =
                    subghz_protocol_came_twee_get_custom_low18(orig_low18);
                target_serial = (came_twee_orig_serial & ~CAME_TWEE_CH_MASK) | target_low18;
                came_twee_temp_active = true;
            }
        }

        if(btn_changed || (target_serial != instance->generic.serial)) {
            uint8_t cnt_parcel = (uint8_t)(instance->generic.data & 0xFU);
            instance->generic.serial = target_serial;
            instance->generic.btn =
                (uint8_t)((target_serial >> CAME_TWEE_BTN_SHIFT) & CAME_TWEE_BTN_MASK);
            instance->generic.data =
                ((uint64_t)CAME_TWEE_FRAME_PREFIX << CAME_TWEE_FRAME_PREFIX_SH) |
                (uint64_t)(instance->generic.serial ^ came_twee_magic_numbers_xor[cnt_parcel]);

            if(!flipper_format_rewind(flipper_format)) {
                FURI_LOG_E(TAG, "Rewind error");
                res = SubGhzProtocolStatusErrorParserOthers;
                break;
            }

            uint8_t key_data[sizeof(uint64_t)] = {0};
            for(size_t i = 0; i < sizeof(uint64_t); i++) {
                key_data[sizeof(uint64_t) - i - 1] = (instance->generic.data >> (i * 8)) & 0xFFU;
            }
            if(!flipper_format_update_hex(flipper_format, "Key", key_data, sizeof(uint64_t))) {
                FURI_LOG_E(TAG, "Unable to update Key");
                res = SubGhzProtocolStatusErrorParserKey;
                break;
            }
        }

        subghz_protocol_encoder_came_twee_get_upload(instance);
        instance->encoder.front = 0; // reset position before start
        instance->min_reached = false;
        instance->stop_on_release = subghz_block_generic_global.endless_tx;
        instance->encoder.is_running = true;
    } while(false);

    return res;
}

void subghz_protocol_encoder_came_twee_stop(void* context) {
    SubGhzProtocolEncoderCameTwee* instance = context;
    instance->encoder.is_running = false;
    instance->encoder.front = 0; // reset position
    instance->min_reached = false;
    instance->stop_on_release = false;
}

void* subghz_protocol_decoder_came_twee_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderCameTwee* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderCameTwee), &subghz_protocol_came_twee);
    subghz_protocol_decoder_came_twee_reset(instance);
    return instance;
}

void subghz_protocol_decoder_came_twee_reset(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderCameTwee* instance = context;
    instance->decoder.parser_step = CameTweeDecoderStepDecoderData;
    instance->decoder.decode_data = 0;
    instance->decoder.decode_count_bit = 0;
    instance->manchester_saved_state = ManchesterStateStart0;
}

static void
    subghz_protocol_decoder_came_twee_check_frame(SubGhzProtocolDecoderCameTwee* instance) {
    // On FM238 (CAME TWIN), carrier-off squelch noise can shift 1..2 extra Manchester bits
    // onto the tail before breaking out, and AFC lock can eat leading preamble bits down to 46.
    for(uint8_t trail = 0; trail <= CAME_TWEE_MAX_TRAIL_BITS; trail++) {
        if(instance->decoder.decode_count_bit < (CAME_TWEE_MIN_BITS + trail)) {
            break;
        }
        const uint8_t bits = instance->decoder.decode_count_bit - trail;
        if(bits > CAME_TWEE_MAX_BITS) {
            continue;
        }
        const uint64_t shifted = instance->decoder.decode_data >> trail;
        uint8_t prefix_bits = bits - CAME_TWEE_FRAME_PREFIX_SH;
        if(prefix_bits > 22) {
            prefix_bits = 22;
        }
        const uint32_t prefix_mask = (1UL << prefix_bits) - 1UL;
        if(((shifted >> CAME_TWEE_FRAME_PREFIX_SH) & prefix_mask) ==
           (CAME_TWEE_FRAME_PREFIX & prefix_mask)) {
            const uint32_t lo = (uint32_t)(shifted & 0xFFFFFFFFULL);
            const uint32_t serial = lo ^ came_twee_magic_numbers_xor[lo & 0xFU];
            if((serial >> 28) != 0U) {
                continue;
            }
            instance->generic.data =
                ((uint64_t)CAME_TWEE_FRAME_PREFIX << CAME_TWEE_FRAME_PREFIX_SH) | lo;
            instance->generic.data_count_bit =
                subghz_protocol_came_twee_const.min_count_bit_for_found;

            if(instance->base.callback) {
                instance->base.callback(&instance->base, instance->base.context);
            }
            return;
        }
    }
}

void subghz_protocol_decoder_came_twee_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderCameTwee* instance = context;
    if(instance->decoder.parser_step == CameTweeDecoderStepReset) {
        subghz_protocol_decoder_came_twee_reset(instance);
    }

    ManchesterEvent event = ManchesterEventReset;
    if(!level) {
        if(DURATION_DIFF(duration, subghz_protocol_came_twee_const.te_short) <=
           subghz_protocol_came_twee_const.te_delta) {
            event = ManchesterEventShortLow;
        } else if(
            DURATION_DIFF(duration, subghz_protocol_came_twee_const.te_long) <=
            subghz_protocol_came_twee_const.te_delta) {
            event = ManchesterEventLongLow;
        } else {
            subghz_protocol_decoder_came_twee_check_frame(instance);
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->manchester_saved_state = ManchesterStateStart0;
            return;
        }
    } else {
        if(DURATION_DIFF(duration, subghz_protocol_came_twee_const.te_short) <=
           subghz_protocol_came_twee_const.te_delta) {
            event = ManchesterEventShortHigh;
        } else if(
            DURATION_DIFF(duration, subghz_protocol_came_twee_const.te_long) <=
            subghz_protocol_came_twee_const.te_delta) {
            event = ManchesterEventLongHigh;
        } else {
            subghz_protocol_decoder_came_twee_check_frame(instance);
            if(duration > (uint32_t)(subghz_protocol_came_twee_const.te_long +
                                     subghz_protocol_came_twee_const.te_delta)) {
                // Idle HIGH merged with bit 53's leading +500 us HIGH: anchor at mid-bit of `1`.
                instance->decoder.decode_data = 1;
                instance->decoder.decode_count_bit = 1;
                instance->manchester_saved_state = ManchesterStateMid0;
            } else {
                // Sub-half-bit HIGH glitch (< 250 us): stay in Start0 so a following LongLow
                // cannot invert Manchester half-bit phase or shift in a phantom 55th bit.
                instance->decoder.decode_data = 0;
                instance->decoder.decode_count_bit = 0;
                instance->manchester_saved_state = ManchesterStateStart0;
            }
            return;
        }
    }

    bool data;
    if(manchester_advance(
           instance->manchester_saved_state, event, &instance->manchester_saved_state, &data)) {
        instance->decoder.decode_data = (instance->decoder.decode_data << 1) | !data;
        if(instance->decoder.decode_count_bit < 64) {
            instance->decoder.decode_count_bit++;
        }
    } else if(instance->manchester_saved_state == ManchesterStateMid1) {
        // Manchester violation: check any completed frame (e.g. FM squelch noise right after
        // bit 0) before discarding partial bits and re-anchoring on this edge.
        subghz_protocol_decoder_came_twee_check_frame(instance);
        if(level) {
            instance->decoder.decode_data = 1;
            instance->decoder.decode_count_bit = 1;
            instance->manchester_saved_state = ManchesterStateMid0;
        } else {
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->manchester_saved_state = ManchesterStateStart0;
        }
    }
}

/* The parcel counter counts down 0xE..0x0 while held, changing every raw frame in one
 * burst. Decode first and hash the invariant decrypted serial so one press logs once. */
static uint8_t subghz_protocol_decoder_came_twee_get_hash_data(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderCameTwee* instance = context;
    subghz_protocol_came_twee_remote_controller(&instance->generic);
    return subghz_protocol_decoder_common_get_hash_data_serial(context);
}

SubGhzProtocolStatus
    subghz_protocol_decoder_came_twee_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderCameTwee* instance = context;
    return subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_came_twee_const.min_count_bit_for_found);
}

void subghz_protocol_decoder_came_twee_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderCameTwee* instance = context;
    subghz_protocol_came_twee_remote_controller(&instance->generic);
    subghz_protocol_came_twee_sync_orig(instance->generic.serial, instance->generic.btn);
    uint32_t code_found_hi = instance->generic.data >> 32;
    uint32_t code_found_lo = instance->generic.data & 0x00000000ffffffff;

    // push protocol data to global variable
    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 4;
    //

    uint16_t channel = (uint16_t)((instance->generic.serial >> 4) & 0x3FFFU);

    furi_string_cat_printf(
        output,
        "%s %db\r\n"
        "Key:0x%lX%08lX\r\n"
        "Sn:%03lX Btn:%X Ch:%04X\r\n"
        "DIP:" DIP_PATTERN "\r\n",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        code_found_hi,
        code_found_lo,
        instance->generic.cnt,
        instance->generic.btn,
        channel,
        CNT_TO_DIP(instance->generic.cnt));
}
