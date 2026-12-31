#include "aok.h"

#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"
#include "common.h"

#include "../blocks/custom_btn_i.h"

#define TAG "SubGhzProtocolAOK"

/*
 * A-OK blind and curtain motor remotes (AC114, AC123), 433.92 MHz AM, 64 bit fixed code.
 * https://github.com/akirjavainen/A-OK
 *
 *   sync    : HIGH ~5.2ms, LOW 2*Te
 *   bit 1   : HIGH 2*Te, LOW Te
 *   bit 0   : HIGH Te,   LOW 2*Te
 *   trailer : HIGH 2*Te, then the next sync after ~5ms, or after Te on some remotes
 *
 * MSB first: 0xA3, serial (24), channel mask (16, channels 1-8 in the first byte), button (8),
 * sum of the 6 bytes after 0xA3 (8).
 */
#define AOK_HEADER  0xA3
#define AOK_SYNC_US 5200
#define AOK_GAP_US  5000

#define AOK_BTN_UP      0x0B
#define AOK_BTN_STOP    0x23
#define AOK_BTN_RELEASE 0x24
#define AOK_BTN_DOWN    0x43
#define AOK_BTN_PROGRAM 0x53

static const SubGhzBlockConst subghz_protocol_aok_const = {
    .te_short = 280,
    .te_long = 590,
    .te_delta = 150,
    .min_count_bit_for_found = 64,
};

struct SubGhzProtocolDecoderAOK {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderAOK);

struct SubGhzProtocolEncoderAOK {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderAOK);

typedef enum {
    AOKDecoderStepReset = 0,
    AOKDecoderStepFoundSync,
    AOKDecoderStepData,
} AOKDecoderStep;

const SubGhzProtocolDecoder subghz_protocol_aok_decoder = {
    .alloc = subghz_protocol_decoder_aok_alloc,
    .free = subghz_protocol_decoder_common_free,

    .feed = subghz_protocol_decoder_aok_feed,
    .reset = subghz_protocol_decoder_common_reset,

    .get_hash_data = subghz_protocol_decoder_common_get_hash_data,
    .serialize = subghz_protocol_decoder_common_serialize,
    .deserialize = subghz_protocol_decoder_aok_deserialize,
    .get_string = subghz_protocol_decoder_aok_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_aok_encoder = {
    .alloc = subghz_protocol_encoder_aok_alloc,
    .free = subghz_protocol_encoder_common_free,

    .deserialize = subghz_protocol_encoder_aok_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_aok = {
    .name = SUBGHZ_PROTOCOL_AOK_NAME,
    .type = SubGhzProtocolTypeStatic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_aok_decoder,
    .encoder = &subghz_protocol_aok_encoder,
};

static uint8_t subghz_protocol_aok_checksum(uint64_t data) {
    // little endian: byte 0 is the checksum itself, byte 7 the header
    return subghz_protocol_blocks_add_bytes((const uint8_t*)&data + 1, 6);
}

static void subghz_protocol_aok_check_remote_controller(SubGhzBlockGeneric* instance) {
    instance->serial = (instance->data >> 32) & 0xFFFFFF;
    instance->btn = (instance->data >> 8) & 0xFF;

    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original(instance->btn);
    }
    subghz_custom_btn_set_max(3);
}

static uint8_t subghz_protocol_aok_get_btn_code(void) {
    switch(subghz_custom_btn_get()) {
    case SUBGHZ_CUSTOM_BTN_UP:
        return AOK_BTN_UP;
    case SUBGHZ_CUSTOM_BTN_DOWN:
        return AOK_BTN_DOWN;
    case SUBGHZ_CUSTOM_BTN_LEFT:
        return AOK_BTN_STOP;
    default:
        // OK restores the captured button
        return subghz_custom_btn_get_original();
    }
}

void* subghz_protocol_encoder_aok_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    // sync + 64 bits + trailer, 2 entries each
    return subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderAOK), &subghz_protocol_aok, 10, 132);
}

// Always true, the bit count is checked on deserialize
static bool subghz_protocol_encoder_aok_get_upload(void* context) {
    SubGhzProtocolEncoderAOK* instance = context;
    const SubGhzBlockConst* c = &subghz_protocol_aok_const;
    size_t index = 0;

    subghz_protocol_aok_check_remote_controller(&instance->generic);
    instance->generic.btn = subghz_protocol_aok_get_btn_code();

    // override button if we change it with signal settings button editor
    if(subghz_block_generic_global_button_override_get(&instance->generic.btn)) {
        FURI_LOG_D(TAG, "Button sucessfully changed to 0x%X", instance->generic.btn);
    }

    uint64_t data = (instance->generic.data & ~0xFFFFULL) | (instance->generic.btn << 8);
    data |= subghz_protocol_aok_checksum(data);
    instance->generic.data = data;

    instance->encoder.upload[index++] = level_duration_make(true, AOK_SYNC_US);
    instance->encoder.upload[index++] = level_duration_make(false, c->te_long);
    for(uint8_t i = 0; i < 64; i++, data <<= 1) {
        const bool bit = data >> 63;
        instance->encoder.upload[index++] =
            level_duration_make(true, bit ? c->te_long : c->te_short);
        instance->encoder.upload[index++] =
            level_duration_make(false, bit ? c->te_short : c->te_long);
    }
    instance->encoder.upload[index++] = level_duration_make(true, c->te_long);
    instance->encoder.upload[index++] = level_duration_make(false, AOK_GAP_US);
    instance->encoder.size_upload = index;
    return true;
}

SubGhzProtocolStatus
    subghz_protocol_encoder_aok_deserialize(void* context, FlipperFormat* flipper_format) {
    SubGhzProtocolEncoderAOK* instance = context;
    SubGhzProtocolStatus ret = subghz_protocol_encoder_common_deserialize(
        context,
        flipper_format,
        subghz_protocol_aok_const.min_count_bit_for_found,
        subghz_protocol_encoder_aok_get_upload);

    if((ret == SubGhzProtocolStatusOk) &&
       !subghz_block_generic_update_hex_u64(flipper_format, "Key", instance->generic.data)) {
        ret = SubGhzProtocolStatusErrorParserKey;
    }
    return ret;
}

void* subghz_protocol_decoder_aok_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    return subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderAOK), &subghz_protocol_aok);
}

void subghz_protocol_decoder_aok_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderAOK* instance = context;
    const SubGhzBlockConst* c = &subghz_protocol_aok_const;

    switch(instance->decoder.parser_step) {
    case AOKDecoderStepReset:
        if(level && (DURATION_DIFF(duration, AOK_SYNC_US) < c->te_delta * 8)) {
            instance->decoder.parser_step = AOKDecoderStepFoundSync;
        }
        break;
    case AOKDecoderStepFoundSync:
        if((!level) && (DURATION_DIFF(duration, c->te_long) < c->te_delta)) {
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->decoder.parser_step = AOKDecoderStepData;
        } else {
            instance->decoder.parser_step = AOKDecoderStepReset;
        }
        break;
    case AOKDecoderStepData:
        if(level) {
            instance->decoder.te_last = duration;
            break;
        }

        // a bit is one long and one short half, long first for 1
        const uint32_t high = instance->decoder.te_last;
        if((DURATION_DIFF(MAX(high, duration), c->te_long) >= c->te_delta) ||
           (DURATION_DIFF(MIN(high, duration), c->te_short) >= c->te_delta)) {
            instance->decoder.parser_step = AOKDecoderStepReset;
            break;
        }
        subghz_protocol_blocks_add_bit(&instance->decoder, high > duration);

        if(instance->decoder.decode_count_bit == c->min_count_bit_for_found) {
            const uint64_t data = instance->decoder.decode_data;
            instance->decoder.parser_step = AOKDecoderStepReset;

            if(((data >> 56) == AOK_HEADER) &&
               ((data & 0xFF) == subghz_protocol_aok_checksum(data))) {
                instance->generic.data = data;
                instance->generic.data_count_bit = instance->decoder.decode_count_bit;
                // leave the checksum out of the hash, it can cancel out a change of button
                instance->decoder.decode_data = data >> 8;
                if(instance->base.callback)
                    instance->base.callback(&instance->base, instance->base.context);
            }
        }
        break;
    }
}

SubGhzProtocolStatus
    subghz_protocol_decoder_aok_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderAOK* instance = context;
    return subghz_block_generic_deserialize_check_count_bit(
        &instance->generic, flipper_format, subghz_protocol_aok_const.min_count_bit_for_found);
}

static const char* subghz_protocol_aok_get_name_button(uint8_t btn) {
    // some remotes also send Up and Down with the top bit set
    switch(btn & 0x7F) {
    case AOK_BTN_UP:
        return "Up";
    case AOK_BTN_STOP:
        return "Stop";
    case AOK_BTN_RELEASE:
        return "Release";
    case AOK_BTN_DOWN:
        return "Down";
    case AOK_BTN_PROGRAM:
        return "Program";
    default:
        return "Unknown";
    }
}

void subghz_protocol_decoder_aok_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderAOK* instance = context;

    subghz_protocol_aok_check_remote_controller(&instance->generic);

    // push protocol data to global variable
    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 8;

    furi_string_cat_printf(
        output,
        "%s %dbit\r\n"
        "Key:%08lX%08lX\r\n"
        "Sn:%06lX\r\n"
        "Btn:%02X - %s\r\n",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (uint32_t)(instance->generic.data >> 32),
        (uint32_t)instance->generic.data,
        instance->generic.serial,
        instance->generic.btn,
        subghz_protocol_aok_get_name_button(instance->generic.btn));

    const uint16_t channels = __builtin_bswap16((uint32_t)instance->generic.data >> 16);
    if(channels & (channels - 1)) {
        furi_string_cat(output, "Ch:Multi\r\n");
    } else {
        furi_string_cat_printf(output, "Ch:%d\r\n", __builtin_ffs(channels));
    }
}
