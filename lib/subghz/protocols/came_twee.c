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
#define CAME_TWEE_MIN_BITS          48
#define CAME_TWEE_MAX_BITS          56
#define CAME_TWEE_MIN_PARCELS       4
#define CAME_TWEE_BTN_MASK          0x0FU
#define CAME_TWEE_BTN_SHIFT         6U
#define CAME_TWEE_CH_MASK           0x3FFFFUL
#define CAME_TWEE_CH_BTN_0          0x36000UL
#define CAME_TWEE_CH_BTN_1          0x18050UL
#define CAME_TWEE_CH_BTN_8          0x33A00UL

/** 
 * Rainbow table Came Twee.
 */
static const uint32_t came_twee_magic_numbers_xor[15] = {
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
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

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

    for(int i = 14; i >= 0; i--) {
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
        if(i == (int)(COUNT_OF(came_twee_magic_numbers_xor) - CAME_TWEE_MIN_PARCELS)) {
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

/** 
 * Analysis of received data
 * @param instance Pointer to a SubGhzBlockGeneric* instance
 */
static void subghz_protocol_came_twee_remote_controller(SubGhzBlockGeneric* instance) {
    /*      Came Twee 54 bit, rolling code 15 parcels with
    *       a decreasing counter from 0xE to 0x0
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
    * the last 32 bits, do XOR by the desired number, divide the result by 4,
    * convert the first 16 bits of the resulting 32-bit number to bin and do
    * bit-by-bit mirroring, adding up to 10 bits
    * 
    * Example
    * Step 1. 0x003FFF721DB79211        => 0x1DB79211
    * Step 4. 0x1DB79211 xor 0x1D1D1D11 => 0x00AA8F00
    * Step 4. 0x00AA8F00 / 4            => 0x002AA3C0
    * Step 5. 0x002AA3C0                => 0x002A
    * Step 6. 0x002A    bin             => b101010
    * Step 7. b101010                   => b0101010000
    * Step 8. b0101010000               => (Dip) Off ON Off ON Off ON Off Off Off Off
    */

    uint8_t cnt_parcel = (uint8_t)(instance->data & 0xF);
    uint32_t data = (uint32_t)(instance->data & 0x0FFFFFFFF);

    // The parcel counter only ever runs 0xE..0x0, so the rainbow table has 15 entries.
    // A noisy 54 bit frame or a hand-edited key can still carry 0xF here - clamp to
    // stay inside the table instead of reading past its end.
    if(cnt_parcel >= COUNT_OF(came_twee_magic_numbers_xor)) {
        cnt_parcel = COUNT_OF(came_twee_magic_numbers_xor) - 1;
    }

    data = (data ^ came_twee_magic_numbers_xor[cnt_parcel]);
    instance->serial = data;
    data /= 4;
    instance->btn = (data >> 4) & 0x0F;
    data >>= 16;
    data = (uint16_t)subghz_protocol_blocks_reverse_key(data, 16);
    instance->cnt = data >> 6;

    // Store btn + 1 so button 0x0 is distinguishable from an unset original (0)
    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original((uint8_t)(instance->btn + 1U));
    }
    const uint8_t orig = (uint8_t)((subghz_custom_btn_get_original() - 1U) & CAME_TWEE_BTN_MASK);
    subghz_custom_btn_set_max(((orig == 0x0U) || (orig == 0x1U) || (orig == 0x8U)) ? 2U : 3U);
}

static uint8_t subghz_protocol_came_twee_get_btn_code(uint8_t fallback_btn) {
    const uint8_t saved = subghz_custom_btn_get_original();
    const uint8_t orig = (saved != 0) ? (uint8_t)((saved - 1U) & CAME_TWEE_BTN_MASK) :
                                        (uint8_t)(fallback_btn & CAME_TWEE_BTN_MASK);
    const uint8_t custom_btn_id = subghz_custom_btn_get();

    if(custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) {
        return orig;
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_UP) {
        switch(orig) {
        case 0x0U:
            return 0x1U;
        case 0x1U:
        case 0x8U:
        default:
            return 0x0U;
        }
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_DOWN) {
        switch(orig) {
        case 0x0U:
        case 0x1U:
            return 0x8U;
        case 0x8U:
        default:
            return 0x1U;
        }
    } else if(custom_btn_id == SUBGHZ_CUSTOM_BTN_LEFT) {
        return 0x8U;
    }

    return orig;
}

static bool subghz_protocol_came_twee_is_factory_ch(uint32_t low18) {
    return (low18 == CAME_TWEE_CH_BTN_0) || (low18 == CAME_TWEE_CH_BTN_1) ||
           (low18 == CAME_TWEE_CH_BTN_8);
}

static uint32_t subghz_protocol_came_twee_apply_btn(uint32_t serial, uint8_t btn) {
    const uint32_t low18 = serial & CAME_TWEE_CH_MASK;
    if(subghz_protocol_came_twee_is_factory_ch(low18)) {
        if(btn == 0x0U) {
            return (serial & ~CAME_TWEE_CH_MASK) | CAME_TWEE_CH_BTN_0;
        } else if(btn == 0x1U) {
            return (serial & ~CAME_TWEE_CH_MASK) | CAME_TWEE_CH_BTN_1;
        } else if(btn == 0x8U) {
            return (serial & ~CAME_TWEE_CH_MASK) | CAME_TWEE_CH_BTN_8;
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

        uint8_t btn = subghz_protocol_came_twee_get_btn_code(instance->generic.btn);
        const bool btn_changed = subghz_block_generic_global_button_override_get(&btn);
        btn &= CAME_TWEE_BTN_MASK;
        if(btn_changed) {
            subghz_custom_btn_set_original((uint8_t)(btn + 1U));
            subghz_custom_btn_set_max(((btn == 0x0U) || (btn == 0x1U) || (btn == 0x8U)) ? 2U : 3U);
            FURI_LOG_D(TAG, "Button changed to 0x%X", btn);
        }

        if(btn_changed || (btn != instance->generic.btn)) {
            uint8_t cnt_parcel = (uint8_t)(instance->generic.data & 0xFU);
            if(cnt_parcel >= COUNT_OF(came_twee_magic_numbers_xor)) {
                cnt_parcel = COUNT_OF(came_twee_magic_numbers_xor) - 1;
            }
            instance->generic.btn = btn;
            instance->generic.serial =
                subghz_protocol_came_twee_apply_btn(instance->generic.serial, btn);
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
    if((instance->decoder.decode_count_bit >= CAME_TWEE_MIN_BITS) &&
       (instance->decoder.decode_count_bit <= CAME_TWEE_MAX_BITS)) {
        uint8_t prefix_bits = instance->decoder.decode_count_bit - CAME_TWEE_FRAME_PREFIX_SH;
        if(prefix_bits > 22) {
            prefix_bits = 22;
        }
        uint32_t prefix_mask = (1UL << prefix_bits) - 1UL;
        if((((instance->decoder.decode_data >> CAME_TWEE_FRAME_PREFIX_SH) & prefix_mask) ==
            (CAME_TWEE_FRAME_PREFIX & prefix_mask)) &&
           ((instance->decoder.decode_data & 0xFU) < COUNT_OF(came_twee_magic_numbers_xor))) {
            instance->generic.data =
                ((uint64_t)CAME_TWEE_FRAME_PREFIX << CAME_TWEE_FRAME_PREFIX_SH) |
                (instance->decoder.decode_data & 0xFFFFFFFFULL);
            instance->generic.data_count_bit =
                subghz_protocol_came_twee_const.min_count_bit_for_found;

            if(instance->base.callback) {
                instance->base.callback(&instance->base, instance->base.context);
            }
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
        // Manchester violation: discard partial bits and re-anchor on this edge.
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
