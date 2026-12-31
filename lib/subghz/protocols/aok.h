#pragma once

#include "base.h"

#define SUBGHZ_PROTOCOL_AOK_NAME "A-OK"

typedef struct SubGhzProtocolDecoderAOK SubGhzProtocolDecoderAOK;
typedef struct SubGhzProtocolEncoderAOK SubGhzProtocolEncoderAOK;

extern const SubGhzProtocolDecoder subghz_protocol_aok_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_aok_encoder;
extern const SubGhzProtocol subghz_protocol_aok;

/**
 * Allocate SubGhzProtocolEncoderAOK.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderAOK* pointer to a SubGhzProtocolEncoderAOK instance
 */
void* subghz_protocol_encoder_aok_alloc(SubGhzEnvironment* environment);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderAOK instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_encoder_aok_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Allocate SubGhzProtocolDecoderAOK.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderAOK* pointer to a SubGhzProtocolDecoderAOK instance
 */
void* subghz_protocol_decoder_aok_alloc(SubGhzEnvironment* environment);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderAOK instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_aok_feed(void* context, bool level, uint32_t duration);

/**
 * Deserialize data SubGhzProtocolDecoderAOK.
 * @param context Pointer to a SubGhzProtocolDecoderAOK instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_decoder_aok_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderAOK instance
 * @param output Resulting text
 */
void subghz_protocol_decoder_aok_get_string(void* context, FuriString* output);
