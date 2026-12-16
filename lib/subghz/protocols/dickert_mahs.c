#include "dickert_mahs.h"

#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"
#include "common.h"

#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_rtc.h>

#define TAG "SubGhzProtocolDickertMAHS"

#define DICKERT_MAHS_UPLOAD_SIZE 128

static const SubGhzBlockConst subghz_protocol_dickert_mahs_const = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 150,
    .min_count_bit_for_found = 36,
};

struct SubGhzProtocolDecoderDickertMAHS {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint32_t tmp[2];
    uint8_t tmp_cnt;
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderDickertMAHS);

struct SubGhzProtocolEncoderDickertMAHS {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderDickertMAHS);

typedef enum {
    DickertMAHSDecoderStepReset = 0,
    DickertMAHSDecoderStepInitial,
    DickertMAHSDecoderStepRecording,
} DickertMAHSDecoderStep;

const SubGhzProtocolDecoder subghz_protocol_dickert_mahs_decoder = {
    .alloc = subghz_protocol_decoder_dickert_mahs_alloc,
    .free = subghz_protocol_decoder_common_free,

    .feed = subghz_protocol_decoder_dickert_mahs_feed,
    .reset = subghz_protocol_decoder_common_reset,

    .get_hash_data = subghz_protocol_decoder_common_get_hash_data,
    .serialize = subghz_protocol_decoder_common_serialize,
    .deserialize = subghz_protocol_decoder_dickert_mahs_deserialize,
    .get_string = subghz_protocol_decoder_dickert_mahs_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_dickert_mahs_encoder = {
    .alloc = subghz_protocol_encoder_dickert_mahs_alloc,
    .free = subghz_protocol_encoder_common_free,

    .deserialize = subghz_protocol_encoder_dickert_mahs_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_dickert_mahs = {
    .name = SUBGHZ_PROTOCOL_DICKERT_MAHS_NAME,
    .type = SubGhzProtocolTypeStatic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_dickert_mahs_decoder,
    .encoder = &subghz_protocol_dickert_mahs_encoder,
};

static void subghz_protocol_dickert_mahs_parse_buffer(
    SubGhzProtocolDecoderDickertMAHS* instance,
    FuriString* output) {
    uint64_t data = instance->generic.data;
    char user_dips[11];
    char fact_dips[9];

    // Decode 18 tristate symbols (36 bits): 10 user dips + 8 factory dips
    // PLUS = 0b11, ZERO = 0b01, MINUS = 0b00
    for(size_t i = 0; i < 18; i++) {
        uint8_t dip = (data >> (34 - (i * 2))) & 0x03;
        char symbol = '?';
        if(dip == 0x01) {
            symbol = '0';
        } else if(dip == 0x00) {
            symbol = '-';
        } else if(dip == 0x03) {
            symbol = '+';
        }
        if(i < 10) {
            user_dips[i] = symbol;
        } else {
            fact_dips[i - 10] = symbol;
        }
    }
    user_dips[10] = '\0';
    fact_dips[8] = '\0';

    uint32_t code_found_hi = data >> 32;
    uint32_t code_found_lo = data & 0x00000000FFFFFFFF;

    furi_string_cat_printf(
        output,
        "%s\r\n"
        "Key:0x%lX%08lX  %dbit\r\n"
        "User-Dips: %s\r\n"
        "Fac-Code: %s\r\n",
        instance->generic.protocol_name,
        code_found_hi,
        code_found_lo,
        instance->generic.data_count_bit,
        user_dips,
        fact_dips);
}

void* subghz_protocol_encoder_dickert_mahs_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    return subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderDickertMAHS),
        &subghz_protocol_dickert_mahs,
        3,
        DICKERT_MAHS_UPLOAD_SIZE);
}

/**
 * Generating an upload from data.
 * @param context Pointer to a SubGhzProtocolEncoderDickertMAHS instance
 * @return true On success
 */
static bool subghz_protocol_encoder_dickert_mahs_get_upload(void* context) {
    furi_assert(context);
    SubGhzProtocolEncoderDickertMAHS* instance = context;
    size_t index = 0;
    size_t size_upload = (instance->generic.data_count_bit * 2) + 2;
    if(size_upload > DICKERT_MAHS_UPLOAD_SIZE) {
        FURI_LOG_E(TAG, "Size upload exceeds allocated encoder buffer.");
        return false;
    }
    instance->encoder.front = 0;
    instance->encoder.size_upload = size_upload;

    instance->encoder.upload[index++] =
        level_duration_make(false, (uint32_t)subghz_protocol_dickert_mahs_const.te_short * 112);
    // Send start bit
    instance->encoder.upload[index++] =
        level_duration_make(true, (uint32_t)subghz_protocol_dickert_mahs_const.te_short);

    //Send key data
    for(uint8_t i = instance->generic.data_count_bit; i > 0; i--) {
        if(bit_read(instance->generic.data, i - 1)) {
            //send bit 1
            instance->encoder.upload[index++] =
                level_duration_make(false, (uint32_t)subghz_protocol_dickert_mahs_const.te_long);
            instance->encoder.upload[index++] =
                level_duration_make(true, (uint32_t)subghz_protocol_dickert_mahs_const.te_short);
        } else {
            //send bit 0
            instance->encoder.upload[index++] =
                level_duration_make(false, (uint32_t)subghz_protocol_dickert_mahs_const.te_short);
            instance->encoder.upload[index++] =
                level_duration_make(true, (uint32_t)subghz_protocol_dickert_mahs_const.te_long);
        }
    }

    return true;
}

SubGhzProtocolStatus
    subghz_protocol_encoder_dickert_mahs_deserialize(void* context, FlipperFormat* flipper_format) {
    return subghz_protocol_encoder_common_deserialize(
        context,
        flipper_format,
        subghz_protocol_dickert_mahs_const.min_count_bit_for_found,
        subghz_protocol_encoder_dickert_mahs_get_upload);
}

void* subghz_protocol_decoder_dickert_mahs_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderDickertMAHS* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderDickertMAHS), &subghz_protocol_dickert_mahs);
    instance->tmp_cnt = 0;
    return instance;
}

void subghz_protocol_decoder_dickert_mahs_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderDickertMAHS* instance = context;

    switch(instance->decoder.parser_step) {
    case DickertMAHSDecoderStepReset:
        if((!level) &&
           (DURATION_DIFF(duration, subghz_protocol_dickert_mahs_const.te_short * 112) <
            subghz_protocol_dickert_mahs_const.te_delta * 35)) {
            //Found header DICKERT_MAHS ~44.8ms
            instance->decoder.parser_step = DickertMAHSDecoderStepInitial;
        }
        break;
    case DickertMAHSDecoderStepInitial:
        if(!level) {
            break;
        } else if(
            DURATION_DIFF(duration, subghz_protocol_dickert_mahs_const.te_short) <
            subghz_protocol_dickert_mahs_const.te_delta) {
            //Found start bit DICKERT_MAHS
            instance->decoder.parser_step = DickertMAHSDecoderStepRecording;
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->tmp_cnt = 0;
        } else {
            instance->decoder.parser_step = DickertMAHSDecoderStepReset;
        }
        break;
    case DickertMAHSDecoderStepRecording:
        if((!level && instance->tmp_cnt == 0) || (level && instance->tmp_cnt == 1)) {
            // End of frame on a long low pause
            if(!level && (instance->tmp_cnt == 0) &&
               (duration > (uint32_t)subghz_protocol_dickert_mahs_const.te_long * 10)) {
                bool is_header =
                    (DURATION_DIFF(duration, subghz_protocol_dickert_mahs_const.te_short * 112) <
                     subghz_protocol_dickert_mahs_const.te_delta * 35);
                instance->decoder.parser_step = is_header ? DickertMAHSDecoderStepInitial :
                                                            DickertMAHSDecoderStepReset;

                if(instance->decoder.decode_count_bit ==
                   subghz_protocol_dickert_mahs_const.min_count_bit_for_found) {
                    instance->generic.serial = 0x0;
                    instance->generic.btn = 0x0;

                    instance->generic.data = instance->decoder.decode_data;
                    instance->generic.data_count_bit = instance->decoder.decode_count_bit;

                    if(instance->base.callback)
                        instance->base.callback(&instance->base, instance->base.context);
                }

                instance->decoder.decode_data = 0;
                instance->decoder.decode_count_bit = 0;
                break;
            }

            instance->tmp[instance->tmp_cnt] = duration;
            instance->tmp_cnt++;

            if(instance->tmp_cnt == 2) {
                instance->tmp_cnt = 0;
                if((instance->decoder.decode_count_bit <
                    subghz_protocol_dickert_mahs_const.min_count_bit_for_found) &&
                   (DURATION_DIFF(instance->tmp[0] + instance->tmp[1], 1200) <
                    subghz_protocol_dickert_mahs_const.te_delta)) {
                    if(DURATION_DIFF(instance->tmp[0], subghz_protocol_dickert_mahs_const.te_long) <
                       subghz_protocol_dickert_mahs_const.te_delta) {
                        subghz_protocol_blocks_add_bit(&instance->decoder, 1);
                    } else if(
                        DURATION_DIFF(
                            instance->tmp[0], subghz_protocol_dickert_mahs_const.te_short) <
                        subghz_protocol_dickert_mahs_const.te_delta) {
                        subghz_protocol_blocks_add_bit(&instance->decoder, 0);
                    } else {
                        instance->decoder.parser_step = DickertMAHSDecoderStepReset;
                    }
                } else {
                    instance->decoder.parser_step = DickertMAHSDecoderStepReset;
                }
            }
        } else {
            instance->tmp_cnt = 0;
            instance->decoder.parser_step = DickertMAHSDecoderStepReset;
        }

        break;
    }
}

SubGhzProtocolStatus
    subghz_protocol_decoder_dickert_mahs_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderDickertMAHS* instance = context;
    return subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_dickert_mahs_const.min_count_bit_for_found);
}

void subghz_protocol_decoder_dickert_mahs_get_string(void* context, FuriString* output) {
    furi_assert(context);
    subghz_protocol_dickert_mahs_parse_buffer(context, output);
}
