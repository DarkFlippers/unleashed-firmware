#include "aerf_otros.h"

#include "keeloq_common.h"
#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/generic_i.h"
#include "../blocks/math.h"
#include "common.h"

/*
 * AERF "Otros" rolling-code gate remote (KeeLoq, 433.92 MHz OOK).
 *
 * Flipper already ships an "AERF" KeeLoq learning type (KEELOQ_LEARNING_AERF, 14), but it
 * cannot read or reproduce these remotes for two independent reasons, which is why this is a
 * dedicated protocol rather than another entry in keeloq.c:
 *
 *   1. Framing. The remote sends a 69-cell frame at Te ~= 283us. The generic KeeLoq decoder
 *      only accepts 64..67-bit frames and locks Te to 400us (or 200us), so the frame never
 *      survives demodulation.
 *
 *   2. Key derivation. The real device does not learn from the raw manufacturer key. It first
 *      inserts a per-remote nibble B into two bytes of the key (byte7 = B, byte3 = swap(B))
 *      and learns from THAT. B is not a function of the button; the original hardware brute-
 *      forces it against a capture. We do the same here: B (0..15) is recovered from the
 *      captured hop by the structural check below, so no extra field needs to be stored.
 *
 * Frame on air (repeated, Te = te_short):
 *   - preamble : 16 x (Te high, Te low)
 *   - header   : (Te high, 10*Te low)
 *   - data     : 69 PWM cells, bit1 = (Te high, 2Te low), bit0 = (2Te high, Te low)
 *                cells  0..31 = hop (encrypted, LSB first)
 *                cells 32..63 = fix = btn[31:28] | serial[27:0]
 *                cells 64..68 = status/framing bits (constant on this family)
 *   - gap      : ~46*Te before the next frame
 *
 * Only the 64 hop+fix cells are stored in Key; the 5 trailing cells are constant and emitted
 * verbatim on transmit.
 */

#define TAG "SubGhzProtocolAERFOtros"

// AERF_Otros manufacturer key (little-endian bytes 5B C5 BB 00 69 4C D6 00), identical to the
// keystore's AERF_Otros entry. Hardcoded so the protocol is self-contained.
#define AERF_OTROS_MF_KEY 0x00D64C6900BBC55BULL

// Number of hop+fix bits kept in Key.
#define AERF_OTROS_KEY_BITS 64u
// Total cells on air (hop + fix + 5 trailing status/framing cells).
#define AERF_OTROS_FRAME_BITS 69u
// Constant trailing cells 64..68 (LSB = cell 64).
#define AERF_OTROS_TRAILER_BITS 0x1Au // 0b11010 read cell64..68 -> 0,1,0,1,1
#define AERF_OTROS_TRAILER_COUNT 5u

// Nominal Te used by the encoder (transmit). The decoder measures Te from each frame's
// header gap instead, so it is tolerant of the real remote's rate drift.
static const SubGhzBlockConst subghz_protocol_aerf_otros_const = {
    .te_short = 283,
    .te_long = 566,
    .te_delta = 120,
    .min_count_bit_for_found = AERF_OTROS_FRAME_BITS,
};

// Decoder acceptance bands (Te is unknown until the header gap is seen).
#define AERF_OTROS_PREAMBLE_MIN 8u // preamble pulses required before the header gap
#define AERF_OTROS_CELL_MIN     150u // shortest plausible preamble/data high|low (us)
#define AERF_OTROS_CELL_MAX     720u // longest plausible single Te cell (us)
#define AERF_OTROS_HDR_GAP_MIN  1300u // header gap = ~10*Te, low bound
#define AERF_OTROS_HDR_GAP_MAX  5500u // header gap, high bound
#define AERF_OTROS_TE_MIN       150u // measured-Te sanity bounds
#define AERF_OTROS_TE_MAX       520u

struct SubGhzProtocolDecoderAERFOtros {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint16_t header_count;
    uint32_t te; // Te measured from the current frame's header gap
    uint32_t te_delta; // acceptance delta derived from te
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderAERFOtros);

struct SubGhzProtocolEncoderAERFOtros {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderAERFOtros);

typedef enum {
    AERFOtrosDecoderStepReset = 0,
    AERFOtrosDecoderStepCheckPreamble,
    AERFOtrosDecoderStepSaveDuration,
    AERFOtrosDecoderStepCheckDuration,
} AERFOtrosDecoderStep;

const SubGhzProtocolDecoder subghz_protocol_aerf_otros_decoder = {
    .alloc = subghz_protocol_decoder_aerf_otros_alloc,
    .free = subghz_protocol_decoder_aerf_otros_free,

    .feed = subghz_protocol_decoder_aerf_otros_feed,
    .reset = subghz_protocol_decoder_aerf_otros_reset,

    .get_hash_data = subghz_protocol_decoder_aerf_otros_get_hash_data,
    .serialize = subghz_protocol_decoder_aerf_otros_serialize,
    .deserialize = subghz_protocol_decoder_aerf_otros_deserialize,
    .get_string = subghz_protocol_decoder_aerf_otros_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_aerf_otros_encoder = {
    .alloc = subghz_protocol_encoder_aerf_otros_alloc,
    .free = subghz_protocol_encoder_aerf_otros_free,

    .deserialize = subghz_protocol_encoder_aerf_otros_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_aerf_otros = {
    .name = SUBGHZ_PROTOCOL_AERF_OTROS_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_aerf_otros_decoder,
    .encoder = &subghz_protocol_aerf_otros_encoder,
};

// --- Crypto -----------------------------------------------------------------

/** Build the per-remote device key from manufacturer key and button nibble B. */
static uint64_t subghz_protocol_aerf_otros_derive_man(uint32_t serial, uint8_t b) {
    uint8_t swapped = (uint8_t)((b << 4) | (b >> 4)); // nibble swap of B
    uint64_t kbtn = (AERF_OTROS_MF_KEY & 0x00FFFFFF00FFFFFFULL) | ((uint64_t)b << 56) |
                    ((uint64_t)swapped << 24);
    uint32_t d = serial & 0x0FFFFFFFu;
    uint32_t k1 = subghz_protocol_keeloq_common_decrypt_derived(
        d | 0x20000000u, kbtn, KEELOQ_NL_EXTEND_LIMIT_AERF_DEC);
    uint32_t k2 = subghz_protocol_keeloq_common_decrypt_derived(
        d | 0x60000000u, kbtn, KEELOQ_NL_EXTEND_LIMIT_AERF_DEC);
    return ((uint64_t)k1 << 32) | k2;
}

/** Recover the button nibble B, device key and counter from a fix+hop pair.
 * B is brute-forced over 0..15 and validated structurally: the decrypted plaintext must carry
 * the serial discriminator and the button, which pins B uniquely. */
static bool subghz_protocol_aerf_otros_recover(
    uint32_t fix,
    uint32_t hop,
    uint8_t* out_b,
    uint64_t* out_man,
    uint16_t* out_cnt) {
    uint32_t serial = fix & 0x0FFFFFFFu;
    uint8_t btn = (uint8_t)(fix >> 28);
    for(uint8_t b = 0; b < 0x10u; b++) {
        uint64_t man = subghz_protocol_aerf_otros_derive_man(serial, b);
        uint32_t pt = subghz_protocol_keeloq_common_decrypt(hop, man);
        if((((pt >> 16) & 0x3FFu) == (serial & 0x3FFu)) && ((uint8_t)(pt >> 28) == btn)) {
            if(out_b) *out_b = b;
            if(out_man) *out_man = man;
            if(out_cnt) *out_cnt = (uint16_t)(pt & 0xFFFFu);
            return true;
        }
    }
    return false;
}

/** Fill generic.serial/btn/cnt from generic.data (fix+hop). */
static void subghz_protocol_aerf_otros_check_remote_controller(SubGhzBlockGeneric* instance) {
    uint32_t fix = (uint32_t)(instance->data >> 32);
    uint32_t hop = (uint32_t)(instance->data & 0xFFFFFFFF);
    uint16_t cnt = 0;
    subghz_protocol_aerf_otros_recover(fix, hop, NULL, NULL, &cnt);
    instance->serial = fix & 0x0FFFFFFFu;
    instance->btn = (uint8_t)(fix >> 28);
    instance->cnt = cnt;
}

// --- Encoder ----------------------------------------------------------------

void* subghz_protocol_encoder_aerf_otros_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderAERFOtros* instance = subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderAERFOtros), &subghz_protocol_aerf_otros, 3, 256);
    return instance;
}

void subghz_protocol_encoder_aerf_otros_free(void* context) {
    furi_assert(context);
    SubGhzProtocolEncoderAERFOtros* instance = context;
    free(instance->encoder.upload);
    free(instance);
}

/** Re-encrypt the hop for the current counter and rebuild generic.data. */
static bool subghz_protocol_encoder_aerf_otros_encrypt(SubGhzProtocolEncoderAERFOtros* instance) {
    uint32_t fix = (uint32_t)(instance->generic.data >> 32);
    uint32_t hop = (uint32_t)(instance->generic.data & 0xFFFFFFFF);
    uint64_t man = 0;
    // Recover the device key from the hop currently in the key.
    if(!subghz_protocol_aerf_otros_recover(fix, hop, NULL, &man, NULL)) {
        return false;
    }
    uint32_t serial = fix & 0x0FFFFFFFu;
    uint8_t btn = (uint8_t)(fix >> 28);
    uint32_t plain = ((uint32_t)btn << 28) | ((serial & 0x3FFu) << 16) |
                     (instance->generic.cnt & 0xFFFFu);
    uint32_t new_hop = subghz_protocol_keeloq_common_encrypt(plain, man);
    instance->generic.data = ((uint64_t)fix << 32) | new_hop;
    return true;
}

/** Advance the rolling counter, then re-encrypt. */
static bool subghz_protocol_encoder_aerf_otros_gen_data(SubGhzProtocolEncoderAERFOtros* instance) {
    // Advance the counter (rolling code), honouring the counter editor / step.
    if(!subghz_block_generic_global_counter_override_get(&instance->generic.cnt)) {
        int32_t mult = furi_hal_subghz_get_rolling_counter_mult();
        if(mult <= 0) mult = 1;
        instance->generic.cnt = (instance->generic.cnt + (uint32_t)mult) & 0xFFFFu;
    } else {
        instance->generic.cnt &= 0xFFFFu;
    }

    return subghz_protocol_encoder_aerf_otros_encrypt(instance);
}

/** Emit one PWM data cell. */
static void subghz_protocol_encoder_aerf_otros_add_bit(
    SubGhzProtocolEncoderAERFOtros* instance,
    size_t* index,
    bool bit,
    uint32_t low_override) {
    uint32_t te_short = subghz_protocol_aerf_otros_const.te_short;
    uint32_t te_long = subghz_protocol_aerf_otros_const.te_long;
    if(bit) {
        // bit 1: short high, long low
        instance->encoder.upload[(*index)++] = level_duration_make(true, te_short);
        instance->encoder.upload[(*index)++] =
            level_duration_make(false, low_override ? low_override : te_long);
    } else {
        // bit 0: long high, short low
        instance->encoder.upload[(*index)++] = level_duration_make(true, te_long);
        instance->encoder.upload[(*index)++] =
            level_duration_make(false, low_override ? low_override : te_short);
    }
}

static bool subghz_protocol_encoder_aerf_otros_get_upload(SubGhzProtocolEncoderAERFOtros* instance) {
    furi_assert(instance);

    if(!subghz_protocol_encoder_aerf_otros_gen_data(instance)) {
        return false;
    }

    uint32_t te_short = subghz_protocol_aerf_otros_const.te_short;
    size_t size_upload = (16 * 2) + 2 + (AERF_OTROS_FRAME_BITS * 2);
    if(size_upload > instance->encoder.size_upload) {
        FURI_LOG_E(TAG, "Size upload exceeds allocated encoder buffer.");
        return false;
    }
    instance->encoder.size_upload = size_upload;

    size_t index = 0;

    // Preamble: 16 x (Te high, Te low)
    for(uint8_t i = 0; i < 16; i++) {
        instance->encoder.upload[index++] = level_duration_make(true, te_short);
        instance->encoder.upload[index++] = level_duration_make(false, te_short);
    }
    // Header: Te high, 10*Te low
    instance->encoder.upload[index++] = level_duration_make(true, te_short);
    instance->encoder.upload[index++] = level_duration_make(false, te_short * 10);

    // Data cells 0..63 (LSB first = cell order)
    for(uint8_t i = 0; i < AERF_OTROS_KEY_BITS; i++) {
        subghz_protocol_encoder_aerf_otros_add_bit(
            instance, &index, bit_read(instance->generic.data, i), 0);
    }
    // Trailing cells 64..68; the last one carries the inter-frame gap as its low.
    for(uint8_t i = 0; i < AERF_OTROS_TRAILER_COUNT; i++) {
        bool bit = (AERF_OTROS_TRAILER_BITS >> i) & 1u;
        uint32_t low_override = (i == AERF_OTROS_TRAILER_COUNT - 1) ? (te_short * 46) : 0;
        subghz_protocol_encoder_aerf_otros_add_bit(instance, &index, bit, low_override);
    }

    return true;
}

SubGhzProtocolStatus
    subghz_protocol_encoder_aerf_otros_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderAERFOtros* instance = context;
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    do {
        if(SubGhzProtocolStatusOk !=
           subghz_block_generic_deserialize_check_count_bit(
               &instance->generic, flipper_format, AERF_OTROS_KEY_BITS)) {
            FURI_LOG_E(TAG, "Deserialize error");
            break;
        }
        subghz_protocol_aerf_otros_check_remote_controller(&instance->generic);

        // Optional value
        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);

        if(!subghz_protocol_encoder_aerf_otros_get_upload(instance)) {
            break;
        }

        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }
        if(!subghz_block_generic_update_hex_u64(flipper_format, "Key", instance->generic.data)) {
            FURI_LOG_E(TAG, "Unable to update Key");
            break;
        }

        instance->encoder.is_running = true;
        res = SubGhzProtocolStatusOk;
    } while(false);

    return res;
}

// --- Decoder ----------------------------------------------------------------

void* subghz_protocol_decoder_aerf_otros_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderAERFOtros* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderAERFOtros), &subghz_protocol_aerf_otros);
    return instance;
}

void subghz_protocol_decoder_aerf_otros_free(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;
    free(instance);
}

void subghz_protocol_decoder_aerf_otros_reset(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;
    instance->decoder.parser_step = AERFOtrosDecoderStepReset;
    instance->header_count = 0;
    instance->te = 0;
    instance->te_delta = 0;
}

/** Return to the idle state, ready for the next frame's preamble. */
static void subghz_protocol_decoder_aerf_otros_restart(SubGhzProtocolDecoderAERFOtros* instance) {
    instance->decoder.parser_step = AERFOtrosDecoderStepReset;
    instance->header_count = 0;
    instance->decoder.decode_data = 0;
    instance->decoder.decode_count_bit = 0;
}

static void subghz_protocol_decoder_aerf_otros_add_data_bit(
    SubGhzProtocolDecoderAERFOtros* instance,
    uint8_t bit) {
    // Keep only the first 64 cells (hop + fix); count the rest.
    if(instance->decoder.decode_count_bit < AERF_OTROS_KEY_BITS) {
        subghz_protocol_blocks_add_bit(&instance->decoder, bit);
    } else {
        instance->decoder.decode_count_bit++;
    }
}

/** Finalize a completed 69-cell frame: only report it if a valid device key exists. */
static void subghz_protocol_decoder_aerf_otros_finalize(SubGhzProtocolDecoderAERFOtros* instance) {
    if(instance->decoder.decode_count_bit != AERF_OTROS_FRAME_BITS) return;
    uint64_t data =
        subghz_protocol_blocks_reverse_key(instance->decoder.decode_data, AERF_OTROS_KEY_BITS);
    uint32_t fix = (uint32_t)(data >> 32);
    uint32_t hop = (uint32_t)(data & 0xFFFFFFFF);
    // Gate on the crypto: reject noise or other protocols that happen to form 69 cells.
    if(!subghz_protocol_aerf_otros_recover(fix, hop, NULL, NULL, NULL)) return;
    instance->generic.data = data;
    instance->generic.data_count_bit = AERF_OTROS_KEY_BITS;
    if(instance->base.callback) instance->base.callback(&instance->base, instance->base.context);
}

void subghz_protocol_decoder_aerf_otros_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;

    switch(instance->decoder.parser_step) {
    case AERFOtrosDecoderStepReset:
        // A preamble/data cell high: Te is still unknown, so accept a broad band.
        if(level && (duration >= AERF_OTROS_CELL_MIN) && (duration <= AERF_OTROS_CELL_MAX)) {
            instance->decoder.parser_step = AERFOtrosDecoderStepCheckPreamble;
            instance->header_count++;
        }
        break;

    case AERFOtrosDecoderStepCheckPreamble:
        if(!level) {
            if((duration >= AERF_OTROS_CELL_MIN) && (duration <= AERF_OTROS_CELL_MAX)) {
                // Preamble low: keep counting, wait for the next high.
                instance->decoder.parser_step = AERFOtrosDecoderStepReset;
            } else if(
                (instance->header_count >= AERF_OTROS_PREAMBLE_MIN) &&
                (duration >= AERF_OTROS_HDR_GAP_MIN) && (duration <= AERF_OTROS_HDR_GAP_MAX)) {
                // Header gap is ~10*Te: measure Te from it.
                uint32_t te = duration / 10u;
                if((te >= AERF_OTROS_TE_MIN) && (te <= AERF_OTROS_TE_MAX)) {
                    instance->te = te;
                    instance->te_delta = (te * 45u) / 100u;
                    if(instance->te_delta < 90u) instance->te_delta = 90u;
                    instance->decoder.decode_data = 0;
                    instance->decoder.decode_count_bit = 0;
                    instance->decoder.parser_step = AERFOtrosDecoderStepSaveDuration;
                } else {
                    subghz_protocol_decoder_aerf_otros_restart(instance);
                }
            } else {
                subghz_protocol_decoder_aerf_otros_restart(instance);
            }
        } else {
            subghz_protocol_decoder_aerf_otros_restart(instance);
        }
        break;

    case AERFOtrosDecoderStepSaveDuration:
        if(level) {
            instance->decoder.te_last = duration;
            instance->decoder.parser_step = AERFOtrosDecoderStepCheckDuration;
        } else {
            subghz_protocol_decoder_aerf_otros_restart(instance);
        }
        break;

    case AERFOtrosDecoderStepCheckDuration:
        if(!level) {
            const uint32_t te = instance->te;
            const uint32_t td = instance->te_delta;
            if(duration >= te * 5u) {
                // Inter-frame gap: classify the final cell from its high, then finalize.
                if(DURATION_DIFF(instance->decoder.te_last, te) < td) {
                    subghz_protocol_decoder_aerf_otros_add_data_bit(instance, 1);
                } else if(DURATION_DIFF(instance->decoder.te_last, te * 2u) < td * 2u) {
                    subghz_protocol_decoder_aerf_otros_add_data_bit(instance, 0);
                }
                subghz_protocol_decoder_aerf_otros_finalize(instance);
                subghz_protocol_decoder_aerf_otros_restart(instance);
            } else if(
                (DURATION_DIFF(instance->decoder.te_last, te) < td) &&
                (DURATION_DIFF(duration, te * 2u) < td * 2u)) {
                subghz_protocol_decoder_aerf_otros_add_data_bit(instance, 1);
                instance->decoder.parser_step = AERFOtrosDecoderStepSaveDuration;
            } else if(
                (DURATION_DIFF(instance->decoder.te_last, te * 2u) < td * 2u) &&
                (DURATION_DIFF(duration, te) < td)) {
                subghz_protocol_decoder_aerf_otros_add_data_bit(instance, 0);
                instance->decoder.parser_step = AERFOtrosDecoderStepSaveDuration;
            } else {
                subghz_protocol_decoder_aerf_otros_restart(instance);
            }
        } else {
            subghz_protocol_decoder_aerf_otros_restart(instance);
        }
        break;
    }
}

uint8_t subghz_protocol_decoder_aerf_otros_get_hash_data(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;
    return subghz_protocol_blocks_get_hash_data(
        &instance->decoder, (instance->decoder.decode_count_bit / 8) + 1);
}

SubGhzProtocolStatus subghz_protocol_decoder_aerf_otros_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;
    return subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
}

SubGhzProtocolStatus
    subghz_protocol_decoder_aerf_otros_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;
    return subghz_block_generic_deserialize_check_count_bit(
        &instance->generic, flipper_format, AERF_OTROS_KEY_BITS);
}

void subghz_protocol_decoder_aerf_otros_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderAERFOtros* instance = context;

    subghz_protocol_aerf_otros_check_remote_controller(&instance->generic);

    uint32_t fix = (uint32_t)(instance->generic.data >> 32);
    uint32_t hop = (uint32_t)(instance->generic.data & 0xFFFFFFFF);
    uint8_t b = 0;
    bool recovered = subghz_protocol_aerf_otros_recover(fix, hop, &b, NULL, NULL);

    // Expose button/counter to the Signal Settings editors.
    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 4;
    subghz_block_generic_global.cnt_is_available = true;
    subghz_block_generic_global.current_cnt = instance->generic.cnt;
    subghz_block_generic_global.cnt_length_bit = 16;

    furi_string_cat_printf(
        output,
        "%s %dbit\r\n"
        "Key:%08lX%08lX\r\n"
        "Fix:%08lX    Cnt:%04lX\r\n"
        "Hop:%08lX    Btn:%X\r\n"
        "Sn:%07lX KeyNib:%X",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (uint32_t)(instance->generic.data >> 32),
        (uint32_t)(instance->generic.data & 0xFFFFFFFF),
        fix,
        instance->generic.cnt,
        hop,
        instance->generic.btn,
        instance->generic.serial,
        recovered ? b : 0);
}
