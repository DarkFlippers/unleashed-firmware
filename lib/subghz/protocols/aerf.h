#pragma once

#include "base.h"

#define SUBGHZ_PROTOCOL_AERF_NAME "AERF"

typedef struct SubGhzProtocolDecoderAERF SubGhzProtocolDecoderAERF;
typedef struct SubGhzProtocolEncoderAERF SubGhzProtocolEncoderAERF;

extern const SubGhzProtocolDecoder subghz_protocol_aerf_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_aerf_encoder;
extern const SubGhzProtocol subghz_protocol_aerf;

/**
 * Allocate SubGhzProtocolEncoderAERF.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderAERF* pointer to a SubGhzProtocolEncoderAERF instance
 */
void* subghz_protocol_encoder_aerf_alloc(SubGhzEnvironment* environment);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderAERF instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_encoder_aerf_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Allocate SubGhzProtocolDecoderAERF.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderAERF* pointer to a SubGhzProtocolDecoderAERF instance
 */
void* subghz_protocol_decoder_aerf_alloc(SubGhzEnvironment* environment);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderAERF instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_aerf_feed(void* context, bool level, uint32_t duration);

/**
 * Deserialize data SubGhzProtocolDecoderAERF.
 * @param context Pointer to a SubGhzProtocolDecoderAERF instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_decoder_aerf_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderAERF instance
 * @param output Resulting text
 */
void subghz_protocol_decoder_aerf_get_string(void* context, FuriString* output);
