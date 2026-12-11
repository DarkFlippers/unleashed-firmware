#pragma once

#include "base.h"

#define SUBGHZ_PROTOCOL_PPA_NAME        "PPA"
#define SUBGHZ_PROTOCOL_PPA_SERIAL_MASK 0x3FFFFFUL

typedef struct SubGhzProtocolDecoderPPA SubGhzProtocolDecoderPPA;
typedef struct SubGhzProtocolEncoderPPA SubGhzProtocolEncoderPPA;

extern const SubGhzProtocolDecoder subghz_protocol_ppa_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_ppa_encoder;
extern const SubGhzProtocol subghz_protocol_ppa;

/**
 * Allocate SubGhzProtocolEncoderPPA.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderPPA* pointer
 */
void* subghz_protocol_encoder_ppa_alloc(SubGhzEnvironment* environment);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderPPA instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_encoder_ppa_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Key generator for Add Manually (56-bit rolling mode).
 * @param context Pointer to a SubGhzProtocolEncoderPPA instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @param serial Serial number, 22 bit
 * @param btn Button code, 2 bit
 * @param cnt Press counter, 11 bit
 * @param preset Modulation to generate for, SubGhzRadioPreset
 * @return true On success
 */
bool subghz_protocol_ppa_create_data(
    void* context,
    FlipperFormat* flipper_format,
    uint32_t serial,
    uint8_t btn,
    uint16_t cnt,
    SubGhzRadioPreset* preset);

/**
 * Allocate SubGhzProtocolDecoderPPA.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderPPA* pointer
 */
void* subghz_protocol_decoder_ppa_alloc(SubGhzEnvironment* environment);

/**
 * Reset internal state of SubGhzProtocolDecoderPPA.
 * @param context Pointer to a SubGhzProtocolDecoderPPA instance
 */
void subghz_protocol_decoder_ppa_reset(void* context);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderPPA instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_ppa_feed(void* context, bool level, uint32_t duration);

/**
 * Getting the hash sum of the last received burst.
 * @param context Pointer to a SubGhzProtocolDecoderPPA instance
 * @return hash Hash sum
 */
uint8_t subghz_protocol_decoder_ppa_get_hash_data(void* context);

/**
 * Deserialize data SubGhzProtocolDecoderPPA.
 * @param context Pointer to a SubGhzProtocolDecoderPPA instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_decoder_ppa_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderPPA instance
 * @param output Resulting description
 */
void subghz_protocol_decoder_ppa_get_string(void* context, FuriString* output);

/**
 * Type of the signal just decoded: 28-bit fixed frames report static, 56-bit paired
 * slow+fast bursts report dynamic.
 * @param context Pointer to a SubGhzProtocolDecoderPPA instance
 * @return Type of this signal
 */
SubGhzProtocolType subghz_protocol_decoder_ppa_get_type(void* context);
