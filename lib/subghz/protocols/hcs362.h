#pragma once

#include <lib/subghz/protocols/base.h>

#define SUBGHZ_PROTOCOL_HCS362_NAME "HCS362"

typedef struct SubGhzProtocolDecoderHCS362 SubGhzProtocolDecoderHCS362;
typedef struct SubGhzProtocolEncoderHCS362 SubGhzProtocolEncoderHCS362;

extern const SubGhzProtocolDecoder subghz_protocol_hcs362_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_hcs362_encoder;
extern const SubGhzProtocol subghz_protocol_hcs362;

/**
 * Allocate SubGhzProtocolEncoderHCS362.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderHCS362* pointer to a SubGhzProtocolEncoderHCS362 instance
 */
void* subghz_protocol_encoder_hcs362_alloc(SubGhzEnvironment* environment);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderHCS362 instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_encoder_hcs362_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Allocate SubGhzProtocolDecoderHCS362.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderHCS362* pointer to a SubGhzProtocolDecoderHCS362 instance
 */
void* subghz_protocol_decoder_hcs362_alloc(SubGhzEnvironment* environment);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderHCS362 instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_hcs362_feed(void* context, bool level, uint32_t duration);

/**
 * Deserialize data SubGhzProtocolDecoderHCS362.
 * @param context Pointer to a SubGhzProtocolDecoderHCS362 instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_decoder_hcs362_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderHCS362 instance
 * @param output Resulting text
 */
void subghz_protocol_decoder_hcs362_get_string(void* context, FuriString* output);
