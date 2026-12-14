#include "holtek_ht6p20b.h"

#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"
#include "common.h"

#include "../blocks/custom_btn_i.h"

/*
 * Holtek HT6P20B / HT6P20D 28-bit OTP fixed-code encoder (also used by PPA Static,
 * Rossi/Garen clones and generic 433.92 / 315 MHz gate/alarm remotes).
 *
 * Frame format (MSB first on the wire):
 *   pilot     : 23*Te LOW, 1*Te HIGH
 *   bit 0     : 1*Te LOW, 2*Te HIGH
 *   bit 1     : 2*Te LOW, 1*Te HIGH
 *   payload   : [27:6] 22-bit address/serial, [5:4] 2-bit button, [3:0] 0x5 (0101) anti-code
 *
 * Requires 5 consecutive identical frames before emitting so 56-bit dynamic PPA bursts
 * (which begin with 4 slow HT6P20B frames before switching to fast rolling frames) never
 * double-decode as static HT6P20B.
 */

#define TAG "SubGhzProtocolHoltekHt6p20b"

#define HT6P20B_BITS         28U
#define HT6P20B_ANTI_CODE    0x5U
#define HT6P20B_BTN_MASK     0x3U
#define HT6P20B_WORD_MASK    0xFFFFFFFUL
#define HT6P20B_PILOT_TE     23U
#define HT6P20B_PILOT_TE_MIN 18U
#define HT6P20B_PILOT_TE_MAX 28U
#define HT6P20B_TE_DEFAULT   500U
#define HT6P20B_TE_MIN       270U
#define HT6P20B_TE_MAX       700U
#define HT6P20B_START_MIN    200U
#define HT6P20B_START_MAX    850U
#define HT6P20B_GAP_MIN      4500U
#define HT6P20B_MIN_REPEATS  5U
#define HT6P20B_TX_REPEATS   8U
#define HT6P20B_UPLOAD_SIZE  (2U + HT6P20B_BITS * 2U)

struct SubGhzProtocolDecoderHoltek_HT6P20B {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint32_t te;
    uint32_t guard;
    uint32_t last_data;
    uint8_t repeat_cnt;
};
SUBGHZ_ASSERT_DECODER_TE_LAYOUT(SubGhzProtocolDecoderHoltek_HT6P20B);

struct SubGhzProtocolEncoderHoltek_HT6P20B {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    uint32_t te;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderHoltek_HT6P20B);

typedef enum {
    Holtek_HT6P20BDecoderStepReset = 0,
    Holtek_HT6P20BDecoderStepFoundStartBit,
    Holtek_HT6P20BDecoderStepSaveDuration,
    Holtek_HT6P20BDecoderStepCheckDuration,
} Holtek_HT6P20BDecoderStep;

static void subghz_protocol_decoder_holtek_ht6p20b_reset(void* context);

const SubGhzProtocolDecoder subghz_protocol_holtek_ht6p20b_decoder = {
    .alloc = subghz_protocol_decoder_holtek_ht6p20b_alloc,
    .free = subghz_protocol_decoder_common_free,

    .feed = subghz_protocol_decoder_holtek_ht6p20b_feed,
    .reset = subghz_protocol_decoder_holtek_ht6p20b_reset,

    .get_hash_data = subghz_protocol_decoder_common_get_hash_data,
    .serialize = subghz_protocol_decoder_common_serialize_te,
    .deserialize = subghz_protocol_decoder_holtek_ht6p20b_deserialize,
    .get_string = subghz_protocol_decoder_holtek_ht6p20b_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_holtek_ht6p20b_encoder = {
    .alloc = subghz_protocol_encoder_holtek_ht6p20b_alloc,
    .free = subghz_protocol_encoder_common_free,

    .deserialize = subghz_protocol_encoder_holtek_ht6p20b_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_holtek_ht6p20b = {
    .name = SUBGHZ_PROTOCOL_HOLTEK_HT6P20B_NAME,
    .type = SubGhzProtocolTypeStatic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_315 | SubGhzProtocolFlag_AM |
            SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save |
            SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_holtek_ht6p20b_decoder,
    .encoder = &subghz_protocol_holtek_ht6p20b_encoder,
};

static void subghz_protocol_holtek_ht6p20b_check_remote_controller(SubGhzBlockGeneric* instance) {
    const uint32_t word = (uint32_t)(instance->data & HT6P20B_WORD_MASK);
    instance->serial = (word >> 6) & SUBGHZ_PROTOCOL_HOLTEK_HT6P20B_SERIAL_MASK;
    instance->btn = (uint8_t)((word >> 4) & HT6P20B_BTN_MASK);

    // Store btn + 1 so button 0x0 is distinguishable from an unset original (0)
    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original((uint8_t)(instance->btn + 1U));
    }
    subghz_custom_btn_set_max(3);
}

static uint8_t subghz_protocol_holtek_ht6p20b_get_btn_code(uint8_t fallback_btn) {
    const uint8_t saved = subghz_custom_btn_get_original();
    const uint8_t orig = (saved != 0) ? (uint8_t)((saved - 1U) & HT6P20B_BTN_MASK) :
                                        (uint8_t)(fallback_btn & HT6P20B_BTN_MASK);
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

void* subghz_protocol_encoder_holtek_ht6p20b_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    return subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderHoltek_HT6P20B),
        &subghz_protocol_holtek_ht6p20b,
        HT6P20B_TX_REPEATS,
        HT6P20B_UPLOAD_SIZE);
}

static bool subghz_protocol_encoder_holtek_ht6p20b_get_upload(
    SubGhzProtocolEncoderHoltek_HT6P20B* instance) {
    furi_assert(instance);

    subghz_protocol_holtek_ht6p20b_check_remote_controller(&instance->generic);

    uint8_t btn = subghz_protocol_holtek_ht6p20b_get_btn_code(instance->generic.btn);
    if(subghz_block_generic_global_button_override_get(&btn)) {
        btn &= HT6P20B_BTN_MASK;
        FURI_LOG_D(TAG, "Button changed to 0x%X", btn);
    }

    instance->generic.btn = btn;
    instance->generic.data =
        ((uint64_t)(instance->generic.serial & SUBGHZ_PROTOCOL_HOLTEK_HT6P20B_SERIAL_MASK) << 6) |
        ((uint64_t)btn << 4) | HT6P20B_ANTI_CODE;

    size_t index = 0;
    const uint32_t te = instance->te;

    instance->encoder.upload[index++] = level_duration_make(false, te * HT6P20B_PILOT_TE);
    instance->encoder.upload[index++] = level_duration_make(true, te);

    for(uint8_t i = HT6P20B_BITS; i > 0; i--) {
        if(bit_read(instance->generic.data, i - 1U)) {
            instance->encoder.upload[index++] = level_duration_make(false, te * 2U);
            instance->encoder.upload[index++] = level_duration_make(true, te);
        } else {
            instance->encoder.upload[index++] = level_duration_make(false, te);
            instance->encoder.upload[index++] = level_duration_make(true, te * 2U);
        }
    }

    instance->encoder.size_upload = index;
    return true;
}

SubGhzProtocolStatus subghz_protocol_encoder_holtek_ht6p20b_deserialize(
    void* context,
    FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderHoltek_HT6P20B* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;
    do {
        instance->encoder.repeat = HT6P20B_TX_REPEATS;
        instance->encoder.front = 0;

        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic, flipper_format, HT6P20B_BITS);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }

        // TE is optional; fall back to nominal 500us when absent or out of range
        uint32_t te = 0;
        instance->te = HT6P20B_TE_DEFAULT;
        if(flipper_format_rewind(flipper_format) &&
           flipper_format_read_uint32(flipper_format, "TE", &te, 1) && (te >= HT6P20B_TE_MIN) &&
           (te <= HT6P20B_TE_MAX)) {
            instance->te = te;
        }

        // Optional Repeat
        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);

        if(!subghz_protocol_encoder_holtek_ht6p20b_get_upload(instance)) {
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
            key_data[sizeof(uint64_t) - i - 1] = (instance->generic.data >> (i * 8)) & 0xFFU;
        }
        if(!flipper_format_update_hex(flipper_format, "Key", key_data, sizeof(uint64_t))) {
            FURI_LOG_E(TAG, "Unable to update Key");
            ret = SubGhzProtocolStatusErrorParserKey;
            break;
        }

        instance->encoder.is_running = true;
    } while(false);

    return ret;
}

void* subghz_protocol_decoder_holtek_ht6p20b_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderHoltek_HT6P20B* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderHoltek_HT6P20B), &subghz_protocol_holtek_ht6p20b);
    subghz_protocol_decoder_holtek_ht6p20b_reset(instance);
    return instance;
}

static void subghz_protocol_decoder_holtek_ht6p20b_reset(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderHoltek_HT6P20B* instance = context;
    instance->decoder.parser_step = Holtek_HT6P20BDecoderStepReset;
    instance->guard = 0;
    instance->last_data = 0;
    instance->repeat_cnt = 0;
}

void subghz_protocol_decoder_holtek_ht6p20b_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderHoltek_HT6P20B* instance = context;

    if((!level) && (duration >= HT6P20B_GAP_MIN)) {
        if((instance->decoder.parser_step == Holtek_HT6P20BDecoderStepSaveDuration) &&
           (instance->decoder.decode_count_bit == HT6P20B_BITS)) {
            const uint32_t word = (uint32_t)(instance->decoder.decode_data & HT6P20B_WORD_MASK);
            const uint32_t te = instance->te / (HT6P20B_BITS * 3U + 1U);
            const uint32_t gap_min = te * HT6P20B_PILOT_TE_MIN;
            const uint32_t gap_max = te * HT6P20B_PILOT_TE_MAX;
            const bool open_exact = (instance->guard >= gap_min) && (instance->guard <= gap_max);
            const bool close_exact = (duration >= gap_min) && (duration <= gap_max);

            if((te >= HT6P20B_TE_MIN) && (te <= HT6P20B_TE_MAX) &&
               ((word & 0xFU) == HT6P20B_ANTI_CODE) && (instance->guard >= gap_min) &&
               (duration >= gap_min) && (open_exact || close_exact)) {
                if((instance->repeat_cnt > 0) && (word == instance->last_data)) {
                    if(instance->repeat_cnt < UINT8_MAX) {
                        instance->repeat_cnt++;
                    }
                } else {
                    instance->last_data = word;
                    instance->repeat_cnt = 1;
                }

                if(instance->repeat_cnt >= HT6P20B_MIN_REPEATS) {
                    instance->te = te;
                    instance->generic.data = word;
                    instance->generic.data_count_bit = HT6P20B_BITS;

                    if(instance->base.callback) {
                        instance->base.callback(&instance->base, instance->base.context);
                    }
                }

                if(duration > gap_max) {
                    instance->repeat_cnt = 0;
                }
            } else {
                instance->repeat_cnt = 0;
            }
        } else {
            instance->repeat_cnt = 0;
        }

        instance->guard = duration;
        instance->decoder.parser_step = Holtek_HT6P20BDecoderStepFoundStartBit;
        return;
    }

    switch(instance->decoder.parser_step) {
    case Holtek_HT6P20BDecoderStepReset:
        break;

    case Holtek_HT6P20BDecoderStepFoundStartBit:
        if(level && (duration >= HT6P20B_START_MIN) && (duration <= HT6P20B_START_MAX)) {
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->te = duration;
            instance->decoder.parser_step = Holtek_HT6P20BDecoderStepSaveDuration;
        } else {
            instance->decoder.parser_step = Holtek_HT6P20BDecoderStepReset;
            instance->repeat_cnt = 0;
        }
        break;

    case Holtek_HT6P20BDecoderStepSaveDuration:
        if((!level) && (instance->decoder.decode_count_bit < HT6P20B_BITS)) {
            instance->decoder.te_last = duration;
            instance->decoder.parser_step = Holtek_HT6P20BDecoderStepCheckDuration;
        } else {
            instance->decoder.parser_step = Holtek_HT6P20BDecoderStepReset;
            instance->repeat_cnt = 0;
        }
        break;

    case Holtek_HT6P20BDecoderStepCheckDuration:
        if(level) {
            const uint32_t low = instance->decoder.te_last;
            const uint32_t period = low + duration;
            bool period_ok = (period >= HT6P20B_TE_MIN * 3U) && (period <= HT6P20B_TE_MAX * 3U);

            if(period_ok && (instance->decoder.decode_count_bit > 0)) {
                const uint32_t ticks = instance->decoder.decode_count_bit * 3U + 1U;
                const uint32_t ref_x3 = instance->te * 3U;
                if(DURATION_DIFF(period * ticks, ref_x3) * 4U >= ref_x3) {
                    period_ok = false;
                }
            }

            if(period_ok && (low * 5U >= period) && (low * 5U <= period * 2U)) {
                subghz_protocol_blocks_add_bit(&instance->decoder, 0);
                instance->te += period;
                instance->decoder.parser_step = Holtek_HT6P20BDecoderStepSaveDuration;
            } else if(period_ok && (low * 5U >= period * 3U) && (low * 5U <= period * 4U)) {
                subghz_protocol_blocks_add_bit(&instance->decoder, 1);
                instance->te += period;
                instance->decoder.parser_step = Holtek_HT6P20BDecoderStepSaveDuration;
            } else {
                instance->decoder.parser_step = Holtek_HT6P20BDecoderStepReset;
                instance->repeat_cnt = 0;
            }
        } else {
            instance->decoder.parser_step = Holtek_HT6P20BDecoderStepReset;
            instance->repeat_cnt = 0;
        }
        break;
    }
}

SubGhzProtocolStatus subghz_protocol_decoder_holtek_ht6p20b_deserialize(
    void* context,
    FlipperFormat* flipper_format) {
    return subghz_protocol_decoder_common_deserialize_te(context, flipper_format, HT6P20B_BITS);
}

void subghz_protocol_decoder_holtek_ht6p20b_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderHoltek_HT6P20B* instance = context;

    subghz_protocol_holtek_ht6p20b_check_remote_controller(&instance->generic);

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 2;

    furi_string_cat_printf(
        output,
        "%s %db\r\n"
        "Key:%07lX\r\n"
        "Sn:%06lX Btn:%X\r\n"
        "Te:%luus",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (uint32_t)(instance->generic.data & HT6P20B_WORD_MASK),
        instance->generic.serial,
        instance->generic.btn,
        instance->te);
}
