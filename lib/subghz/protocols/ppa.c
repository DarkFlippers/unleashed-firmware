#include "ppa.h"
#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"
#include "common.h"

#include "../blocks/custom_btn_i.h"

#define TAG "PPA"

#define PPA_FRAME_BITS   28U
#define PPA_STATIC_BITS  28U
#define PPA_ROLLING_BITS 56U

#define PPA_TE_SLOW       500U
#define PPA_TE_FAST       250U
#define PPA_GAP_SLOW      12260U
#define PPA_GAP_FAST      6280U
#define PPA_GAP_FAST_MIN  4500U
#define PPA_GAP_SLOW_MIN  8500U
#define PPA_GAP_BURST_END 20000U
#define PPA_GAP_RESET     40000U

#define PPA_SLOW_REPEATS   4U
#define PPA_FAST_REPEATS   3U
#define PPA_STATIC_REPEATS 8U
#define PPA_STATIC_MIN_REP 5U
#define PPA_STATIC_LIVE    7U
#define PPA_FRAME_LEVELS   (2U + PPA_FRAME_BITS * 2U)
#define PPA_UPLOAD_SIZE    (PPA_STATIC_REPEATS * PPA_FRAME_LEVELS)

#define PPA_ANTI_SLOW    0x5U
#define PPA_ANTI_FAST    0x8U
#define PPA_BTN_MASK     0x3U
#define PPA_CNT_MASK     0x7FFU
#define PPA_PAYLOAD_MASK 0xFFFFFFUL
#define PPA_WORD_MASK    0xFFFFFFFUL

static const SubGhzBlockConst subghz_protocol_ppa_const = {
    .te_short = PPA_TE_FAST,
    .te_long = PPA_TE_FAST * 2,
    .te_delta = 130,
    .min_count_bit_for_found = PPA_STATIC_BITS,
};

static const uint32_t ppa_v_basis[11] = {
    0xCCA3E6UL,
    0xA7E18CUL,
    0x8258B9UL,
    0xC1ACDCUL,
    0xB17E11UL,
    0x0997F7UL,
    0x4D6305UL,
    0x7F81FCUL,
    0xFE7001UL,
    0x2E10FFUL,
    0x9788FFUL,
};

/* Left-inverse rows over GF(2): parity(L(c) & ppa_v_inv[i]) == ((c >> i) & 1). */
static const uint16_t ppa_v_inv[11] = {
    0x025CU,
    0x012EU,
    0x01EEU,
    0x018EU,
    0x03E2U,
    0x02D4U,
    0x016AU,
    0x01CCU,
    0x0139U,
    0x0B08U,
    0x0B82U,
};

typedef enum {
    PPADecoderStepReset = 0,
    PPADecoderStepPilot,
    PPADecoderStepSaveLow,
    PPADecoderStepCheckHigh,
} PPADecoderStep;

struct SubGhzProtocolDecoderPPA {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint32_t last_slow;
    uint32_t last_gap;
    uint8_t slow_repeats;
    bool is_fast;
    bool rolling_seen;
    bool fast_emitted;
    bool static_emitted;
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderPPA);

struct SubGhzProtocolEncoderPPA {
    SubGhzProtocolEncoderBase base;
    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderPPA);

const SubGhzProtocolDecoder subghz_protocol_ppa_decoder = {
    .alloc = subghz_protocol_decoder_ppa_alloc,
    .free = subghz_protocol_decoder_common_free,

    .feed = subghz_protocol_decoder_ppa_feed,
    .reset = subghz_protocol_decoder_ppa_reset,

    .get_hash_data = subghz_protocol_decoder_ppa_get_hash_data,
    .serialize = subghz_protocol_decoder_common_serialize,
    .deserialize = subghz_protocol_decoder_ppa_deserialize,
    .get_string = subghz_protocol_decoder_ppa_get_string,
    .get_type = subghz_protocol_decoder_ppa_get_type,
};

const SubGhzProtocolEncoder subghz_protocol_ppa_encoder = {
    .alloc = subghz_protocol_encoder_ppa_alloc,
    .free = subghz_protocol_encoder_common_free,

    .deserialize = subghz_protocol_encoder_ppa_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_ppa = {
    .name = SUBGHZ_PROTOCOL_PPA_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_ppa_decoder,
    .encoder = &subghz_protocol_ppa_encoder,
};

static uint32_t ppa_linear_mask(uint16_t cnt) {
    uint32_t mask = 0;
    for(uint8_t i = 0; i < 11; i++) {
        if((cnt >> i) & 1U) {
            mask ^= ppa_v_basis[i];
        }
    }
    return mask;
}

static uint16_t ppa_solve_counter(uint32_t diff) {
    uint16_t cnt = 0;
    const uint16_t low16 = (uint16_t)(diff & 0xFFFFU);
    for(uint8_t i = 0; i < 11; i++) {
        if(__builtin_parity((unsigned)(low16 & ppa_v_inv[i]))) {
            cnt |= (uint16_t)(1U << i);
        }
    }
    return cnt;
}

static uint32_t ppa_base_mask(uint32_t serial) {
    serial &= SUBGHZ_PROTOCOL_PPA_SERIAL_MASK;
    if(serial == 0x23F7A0UL) return 0x173279UL;
    if(serial == 0x1D21BCUL) return 0x69C3EFUL;

    const uint8_t sb[3] = {
        (uint8_t)((serial >> 16) & 0xFFU),
        (uint8_t)((serial >> 8) & 0xFFU),
        (uint8_t)(serial & 0xFFU),
    };
    const uint8_t c0 = subghz_protocol_blocks_crc8(sb, sizeof(sb), 0x31U, 0x00U);
    const uint8_t b0 = (uint8_t)(sb[2] ^ c0 ^ 0x20U);
    const uint8_t pair1[2] = {sb[1], c0};
    const uint8_t pair2[2] = {sb[2], c0};
    const uint8_t b1 = subghz_protocol_blocks_crc8(pair1, sizeof(pair1), 0x31U, 0x00U);
    const uint8_t b2 =
        (uint8_t)(subghz_protocol_blocks_crc8(pair2, sizeof(pair2), 0x31U, 0x00U) ^ 0xE2U);
    return ((uint32_t)b2 << 16) | ((uint32_t)b1 << 8) | b0;
}

static uint32_t ppa_pack_slow(uint32_t serial, uint8_t btn) {
    return ((serial & SUBGHZ_PROTOCOL_PPA_SERIAL_MASK) << 6) |
           ((uint32_t)(btn & PPA_BTN_MASK) << 4) | PPA_ANTI_SLOW;
}

static uint64_t ppa_pack_rolling(uint32_t serial, uint8_t btn, uint32_t payload) {
    const uint32_t slow = ppa_pack_slow(serial, btn);
    const uint32_t fast = ((payload & PPA_PAYLOAD_MASK) << 4) | PPA_ANTI_FAST;
    return ((uint64_t)slow << PPA_FRAME_BITS) | (uint64_t)fast;
}

/* Unpacks either a 28-bit static frame or a 56-bit paired rolling burst.
 * For rolling bursts, solve_counter is a left-inverse of ppa_linear_mask, so
 * origin = payload ^ L(cnt) preserves any unknown remote's coset across TX. */
static void subghz_protocol_ppa_check_remote_controller(
    SubGhzBlockGeneric* instance,
    uint32_t* origin_out) {
    if(instance->data_count_bit == PPA_STATIC_BITS) {
        const uint32_t slow = (uint32_t)(instance->data & PPA_WORD_MASK);
        instance->serial = (slow >> 6) & SUBGHZ_PROTOCOL_PPA_SERIAL_MASK;
        instance->btn = (uint8_t)((slow >> 4) & PPA_BTN_MASK);
        instance->cnt = 0;
        if(origin_out) *origin_out = 0;
    } else {
        const uint32_t slow = (uint32_t)((instance->data >> PPA_FRAME_BITS) & PPA_WORD_MASK);
        const uint32_t fast = (uint32_t)(instance->data & PPA_WORD_MASK);
        const uint32_t payload = (fast >> 4) & PPA_PAYLOAD_MASK;

        instance->serial = (slow >> 6) & SUBGHZ_PROTOCOL_PPA_SERIAL_MASK;
        instance->btn = (uint8_t)((slow >> 4) & PPA_BTN_MASK);

        const uint32_t base = ppa_base_mask(instance->serial);
        const uint16_t cnt = ppa_solve_counter(payload ^ base);
        instance->cnt = cnt;

        if(origin_out) {
            *origin_out = (payload ^ ppa_linear_mask(cnt)) & PPA_PAYLOAD_MASK;
        }
    }

    // Store btn + 1 so button 0x0 is distinguishable from an unset original (0)
    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original((uint8_t)(instance->btn + 1U));
    }
    subghz_custom_btn_set_max(3);
}

static uint8_t subghz_protocol_ppa_get_btn_code(void) {
    const uint8_t saved = subghz_custom_btn_get_original();
    const uint8_t orig = (saved != 0) ? (uint8_t)((saved - 1U) & PPA_BTN_MASK) : 0x1U;
    const uint8_t custom_btn_id = subghz_custom_btn_get();

    if(custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) {
        return orig;
    }

    static const uint8_t btn_map[4][3] = {
        /* orig 0x0 -> UP, DOWN, LEFT */ {0x1U, 0x2U, 0x3U},
        /* orig 0x1 -> UP, DOWN, LEFT */ {0x2U, 0x3U, 0x0U},
        /* orig 0x2 -> UP, DOWN, LEFT */ {0x1U, 0x3U, 0x0U},
        /* orig 0x3 -> UP, DOWN, LEFT */ {0x1U, 0x2U, 0x0U},
    };
    if(custom_btn_id <= SUBGHZ_CUSTOM_BTN_LEFT) {
        return btn_map[orig][custom_btn_id - 1U];
    }
    return orig;
}

static SubGhzProtocolStatus subghz_protocol_ppa_deserialize_key(
    SubGhzBlockGeneric* generic,
    FlipperFormat* flipper_format) {
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize(generic, flipper_format);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }
    if((generic->data_count_bit != PPA_STATIC_BITS) &&
       (generic->data_count_bit != PPA_ROLLING_BITS)) {
        return SubGhzProtocolStatusErrorValueBitCount;
    }
    return SubGhzProtocolStatusOk;
}

void* subghz_protocol_encoder_ppa_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    return subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderPPA), &subghz_protocol_ppa, 1, PPA_UPLOAD_SIZE);
}

static void subghz_protocol_ppa_append_frame(
    LevelDuration* upload,
    size_t* index,
    uint32_t word,
    uint32_t te,
    uint32_t gap) {
    size_t idx = *index;
    upload[idx++] = level_duration_make(false, gap);
    upload[idx++] = level_duration_make(true, te);

    for(uint8_t bit = PPA_FRAME_BITS; bit > 0; bit--) {
        if(bit_read(word, bit - 1U)) {
            upload[idx++] = level_duration_make(false, te * 2U);
            upload[idx++] = level_duration_make(true, te);
        } else {
            upload[idx++] = level_duration_make(false, te);
            upload[idx++] = level_duration_make(true, te * 2U);
        }
    }
    *index = idx;
}

static bool subghz_protocol_encoder_ppa_get_upload(SubGhzProtocolEncoderPPA* instance) {
    furi_assert(instance);

    uint32_t origin = 0;
    subghz_protocol_ppa_check_remote_controller(&instance->generic, &origin);

    instance->generic.btn = subghz_protocol_ppa_get_btn_code();
    if(subghz_block_generic_global_button_override_get(&instance->generic.btn)) {
        instance->generic.btn &= PPA_BTN_MASK;
        FURI_LOG_D(TAG, "Button changed to 0x%X", instance->generic.btn);
    }

    size_t index = 0;

    if(instance->generic.data_count_bit == PPA_STATIC_BITS) {
        const uint32_t slow = ppa_pack_slow(instance->generic.serial, instance->generic.btn);
        instance->generic.data = slow;

        for(uint8_t i = 0; i < PPA_STATIC_REPEATS; i++) {
            subghz_protocol_ppa_append_frame(
                instance->encoder.upload, &index, slow, PPA_TE_SLOW, PPA_GAP_SLOW);
        }
    } else {
        if(furi_hal_subghz_get_rolling_counter_mult() != -0x7FFFFFFF) {
            if(!subghz_block_generic_global_counter_override_get(&instance->generic.cnt)) {
                instance->generic.cnt += furi_hal_subghz_get_rolling_counter_mult();
            }
        } else {
            instance->generic.cnt += 1U;
        }
        instance->generic.cnt &= PPA_CNT_MASK;

        const uint32_t payload = (origin ^ ppa_linear_mask((uint16_t)instance->generic.cnt)) &
                                 PPA_PAYLOAD_MASK;
        instance->generic.data =
            ppa_pack_rolling(instance->generic.serial, instance->generic.btn, payload);

        const uint32_t slow =
            (uint32_t)((instance->generic.data >> PPA_FRAME_BITS) & PPA_WORD_MASK);
        const uint32_t fast = (uint32_t)(instance->generic.data & PPA_WORD_MASK);

        for(uint8_t i = 0; i < PPA_SLOW_REPEATS; i++) {
            subghz_protocol_ppa_append_frame(
                instance->encoder.upload, &index, slow, PPA_TE_SLOW, PPA_GAP_SLOW);
        }
        for(uint8_t i = 0; i < PPA_FAST_REPEATS; i++) {
            subghz_protocol_ppa_append_frame(
                instance->encoder.upload, &index, fast, PPA_TE_FAST, PPA_GAP_FAST);
        }
    }

    instance->encoder.size_upload = index;
    return true;
}

bool subghz_protocol_ppa_create_data(
    void* context,
    FlipperFormat* flipper_format,
    uint32_t serial,
    uint8_t btn,
    uint16_t cnt,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolEncoderPPA* instance = context;

    instance->generic.serial = serial & SUBGHZ_PROTOCOL_PPA_SERIAL_MASK;
    instance->generic.btn = btn & PPA_BTN_MASK;
    instance->generic.cnt = cnt & PPA_CNT_MASK;
    instance->generic.data_count_bit = PPA_ROLLING_BITS;

    const uint32_t payload = (ppa_base_mask(instance->generic.serial) ^
                              ppa_linear_mask((uint16_t)instance->generic.cnt)) &
                             PPA_PAYLOAD_MASK;
    instance->generic.data =
        ppa_pack_rolling(instance->generic.serial, instance->generic.btn, payload);

    return subghz_block_generic_serialize(&instance->generic, flipper_format, preset) ==
           SubGhzProtocolStatusOk;
}

SubGhzProtocolStatus
    subghz_protocol_encoder_ppa_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderPPA* instance = context;
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    do {
        instance->encoder.repeat = 1;
        instance->encoder.front = 0;

        res = subghz_protocol_ppa_deserialize_key(&instance->generic, flipper_format);
        if(res != SubGhzProtocolStatusOk) {
            break;
        }

        flipper_format_rewind(flipper_format);
        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);

        if(!subghz_protocol_encoder_ppa_get_upload(instance)) {
            res = SubGhzProtocolStatusErrorEncoderGetUpload;
            break;
        }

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

        instance->encoder.is_running = true;
    } while(false);

    return res;
}

void* subghz_protocol_decoder_ppa_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderPPA* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderPPA), &subghz_protocol_ppa);
    subghz_protocol_decoder_ppa_reset(instance);
    return instance;
}

void subghz_protocol_decoder_ppa_reset(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderPPA* instance = context;
    instance->decoder.parser_step = PPADecoderStepReset;
    instance->last_slow = 0;
    instance->last_gap = 0;
    instance->slow_repeats = 0;
    instance->is_fast = false;
    instance->rolling_seen = false;
    instance->fast_emitted = false;
    instance->static_emitted = false;
}

uint8_t subghz_protocol_decoder_ppa_get_hash_data(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderPPA* instance = context;
    uint32_t slow = (instance->generic.data_count_bit == PPA_STATIC_BITS) ?
                        (uint32_t)(instance->generic.data & PPA_WORD_MASK) :
                        (uint32_t)((instance->generic.data >> PPA_FRAME_BITS) & PPA_WORD_MASK);
    const uint32_t serial = (slow >> 6) & SUBGHZ_PROTOCOL_PPA_SERIAL_MASK;
    const uint8_t btn = (uint8_t)((slow >> 4) & PPA_BTN_MASK);
    const uint8_t ser_fold = (uint8_t)(serial ^ (serial >> 8) ^ (serial >> 16));

    if(instance->generic.data_count_bit == PPA_STATIC_BITS) {
        return (uint8_t)(ser_fold + btn * 61U);
    }
    const uint32_t fast = (uint32_t)(instance->generic.data & PPA_WORD_MASK);
    const uint32_t payload = (fast >> 4) & PPA_PAYLOAD_MASK;
    const uint16_t cnt = ppa_solve_counter(payload ^ ppa_base_mask(serial));
    return (uint8_t)((cnt & 0xFFU) + ser_fold + btn * 61U);
}

static void subghz_protocol_decoder_ppa_emit(
    SubGhzProtocolDecoderPPA* instance,
    uint16_t bits,
    uint64_t data) {
    instance->generic.data = data;
    instance->generic.data_count_bit = bits;
    if(instance->base.callback) {
        instance->base.callback(&instance->base, instance->base.context);
    }
}

void subghz_protocol_decoder_ppa_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderPPA* instance = context;

    if((!level) && (duration >= PPA_GAP_FAST_MIN)) {
        if((instance->decoder.parser_step == PPADecoderStepSaveLow) &&
           (instance->decoder.decode_count_bit == PPA_FRAME_BITS)) {
            const uint32_t word = (uint32_t)(instance->decoder.decode_data & PPA_WORD_MASK);
            if(!instance->is_fast) {
                if((word & 0xFU) == PPA_ANTI_SLOW) {
                    if((instance->slow_repeats > 0) && (word == instance->last_slow)) {
                        if(instance->slow_repeats < UINT8_MAX) {
                            instance->slow_repeats++;
                        }
                    } else {
                        instance->last_slow = word;
                        instance->slow_repeats = 1;
                        instance->rolling_seen = false;
                        instance->static_emitted = false;
                    }
                    instance->fast_emitted = false;

                    /* Rolling bursts switch to FAST after 4 SLOW frames; 7+ identical SLOW
                     * frames with no FAST frame in this press identifies a static remote. */
                    if(!instance->rolling_seen && (instance->slow_repeats >= PPA_STATIC_LIVE)) {
                        instance->static_emitted = true;
                        subghz_protocol_decoder_ppa_emit(
                            instance, PPA_STATIC_BITS, instance->last_slow);
                    }
                }
            } else if(((word & 0xFU) == PPA_ANTI_FAST) && (instance->slow_repeats > 0)) {
                instance->rolling_seen = true;
                if(!instance->fast_emitted) {
                    instance->fast_emitted = true;
                    subghz_protocol_decoder_ppa_emit(
                        instance,
                        PPA_ROLLING_BITS,
                        ((uint64_t)instance->last_slow << PPA_FRAME_BITS) | (uint64_t)word);
                }
            }
        }

        if(duration > PPA_GAP_BURST_END) {
            if(!instance->rolling_seen && !instance->static_emitted &&
               (instance->slow_repeats >= PPA_STATIC_MIN_REP)) {
                instance->static_emitted = true;
                subghz_protocol_decoder_ppa_emit(instance, PPA_STATIC_BITS, instance->last_slow);
            }
            if(duration > PPA_GAP_RESET) {
                instance->slow_repeats = 0;
                instance->rolling_seen = false;
                instance->fast_emitted = false;
                instance->static_emitted = false;
            }
        }

        instance->last_gap = duration;
        instance->decoder.parser_step = PPADecoderStepPilot;
        return;
    }

    switch(instance->decoder.parser_step) {
    case PPADecoderStepReset:
        break;

    case PPADecoderStepPilot:
        if(level) {
            if((instance->last_gap >= PPA_GAP_SLOW_MIN) && (duration >= 350U) &&
               (duration <= 700U)) {
                instance->is_fast = false;
                instance->decoder.decode_data = 0;
                instance->decoder.decode_count_bit = 0;
                instance->decoder.parser_step = PPADecoderStepSaveLow;
            } else if(
                (instance->last_gap < PPA_GAP_SLOW_MIN) && (instance->slow_repeats > 0) &&
                (duration >= 150U) && (duration < 350U)) {
                instance->is_fast = true;
                instance->decoder.decode_data = 0;
                instance->decoder.decode_count_bit = 0;
                instance->decoder.parser_step = PPADecoderStepSaveLow;
            } else {
                instance->decoder.parser_step = PPADecoderStepReset;
            }
        } else {
            instance->decoder.parser_step = PPADecoderStepReset;
        }
        break;

    case PPADecoderStepSaveLow:
        if((!level) && (instance->decoder.decode_count_bit < PPA_FRAME_BITS)) {
            instance->decoder.te_last = duration;
            instance->decoder.parser_step = PPADecoderStepCheckHigh;
        } else {
            instance->decoder.parser_step = PPADecoderStepReset;
        }
        break;

    case PPADecoderStepCheckHigh:
        if(level) {
            const uint32_t period = instance->decoder.te_last + duration;
            if(!instance->is_fast) {
                if(DURATION_DIFF(period, PPA_TE_SLOW * 3U) >= 220U) {
                    instance->decoder.parser_step = PPADecoderStepReset;
                } else if(
                    (DURATION_DIFF(instance->decoder.te_last, PPA_TE_SLOW) < 200U) &&
                    (DURATION_DIFF(duration, PPA_TE_SLOW * 2U) < 220U)) {
                    subghz_protocol_blocks_add_bit(&instance->decoder, 0);
                    instance->decoder.parser_step = PPADecoderStepSaveLow;
                } else if(
                    (DURATION_DIFF(instance->decoder.te_last, PPA_TE_SLOW * 2U) < 220U) &&
                    (DURATION_DIFF(duration, PPA_TE_SLOW) < 200U)) {
                    subghz_protocol_blocks_add_bit(&instance->decoder, 1);
                    instance->decoder.parser_step = PPADecoderStepSaveLow;
                } else {
                    instance->decoder.parser_step = PPADecoderStepReset;
                }
            } else {
                if(DURATION_DIFF(period, PPA_TE_FAST * 3U) >= 130U) {
                    instance->decoder.parser_step = PPADecoderStepReset;
                } else if(
                    (DURATION_DIFF(instance->decoder.te_last, PPA_TE_FAST) < 120U) &&
                    (DURATION_DIFF(duration, PPA_TE_FAST * 2U) < 130U)) {
                    subghz_protocol_blocks_add_bit(&instance->decoder, 0);
                    instance->decoder.parser_step = PPADecoderStepSaveLow;
                } else if(
                    (DURATION_DIFF(instance->decoder.te_last, PPA_TE_FAST * 2U) < 130U) &&
                    (DURATION_DIFF(duration, PPA_TE_FAST) < 120U)) {
                    subghz_protocol_blocks_add_bit(&instance->decoder, 1);
                    instance->decoder.parser_step = PPADecoderStepSaveLow;
                } else {
                    instance->decoder.parser_step = PPADecoderStepReset;
                }
            }
        } else {
            instance->decoder.parser_step = PPADecoderStepReset;
        }
        break;
    }
}

SubGhzProtocolStatus
    subghz_protocol_decoder_ppa_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderPPA* instance = context;
    return subghz_protocol_ppa_deserialize_key(&instance->generic, flipper_format);
}

void subghz_protocol_decoder_ppa_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderPPA* instance = context;

    uint32_t origin = 0;
    subghz_protocol_ppa_check_remote_controller(&instance->generic, &origin);

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 2;

    if(instance->generic.data_count_bit == PPA_STATIC_BITS) {
        subghz_block_generic_global.cnt_is_available = false;

        furi_string_printf(
            output,
            "%s %db\r\n"
            "Key:%07lX\r\n"
            "Sn:%06lX Btn:%01X\r\n"
            "Static",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            (uint32_t)(instance->generic.data & PPA_WORD_MASK),
            instance->generic.serial,
            instance->generic.btn);
        return;
    }

    const uint32_t fast = (uint32_t)(instance->generic.data & PPA_WORD_MASK);
    const uint32_t payload = (fast >> 4) & PPA_PAYLOAD_MASK;

    subghz_block_generic_global.cnt_is_available = true;
    subghz_block_generic_global.cnt_length_bit = 11;
    subghz_block_generic_global.current_cnt = instance->generic.cnt;

    furi_string_printf(
        output,
        "%s %db\r\n"
        "Key:%06lX%08lX\r\n"
        "Sn:%06lX Btn:%01X Cnt:%03lX\r\n"
        "Rolling Hop:%06lX",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (uint32_t)((instance->generic.data >> 32) & 0xFFFFFFUL),
        (uint32_t)(instance->generic.data & 0xFFFFFFFFUL),
        instance->generic.serial,
        instance->generic.btn,
        instance->generic.cnt,
        payload);
}

SubGhzProtocolType subghz_protocol_decoder_ppa_get_type(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderPPA* instance = context;

    if(instance->generic.data_count_bit == PPA_STATIC_BITS) {
        return SubGhzProtocolTypeStatic;
    }
    return SubGhzProtocolTypeDynamic;
}
