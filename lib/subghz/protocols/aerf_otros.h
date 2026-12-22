#pragma once

#include "base.h"

#define SUBGHZ_PROTOCOL_AERF_OTROS_NAME "AERF Otros"

typedef struct SubGhzProtocolDecoderAERFOtros SubGhzProtocolDecoderAERFOtros;
typedef struct SubGhzProtocolEncoderAERFOtros SubGhzProtocolEncoderAERFOtros;

extern const SubGhzProtocolDecoder subghz_protocol_aerf_otros_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_aerf_otros_encoder;
extern const SubGhzProtocol subghz_protocol_aerf_otros;

/**
 * Allocate SubGhzProtocolEncoderAERFOtros.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderAERFOtros* pointer to a SubGhzProtocolEncoderAERFOtros instance
 */
void* subghz_protocol_encoder_aerf_otros_alloc(SubGhzEnvironment* environment);

/**
 * Free SubGhzProtocolEncoderAERFOtros.
 * @param context Pointer to a SubGhzProtocolEncoderAERFOtros instance
 */
void subghz_protocol_encoder_aerf_otros_free(void* context);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderAERFOtros instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_encoder_aerf_otros_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Allocate SubGhzProtocolDecoderAERFOtros.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderAERFOtros* pointer to a SubGhzProtocolDecoderAERFOtros instance
 */
void* subghz_protocol_decoder_aerf_otros_alloc(SubGhzEnvironment* environment);

/**
 * Free SubGhzProtocolDecoderAERFOtros.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 */
void subghz_protocol_decoder_aerf_otros_free(void* context);

/**
 * Reset decoder SubGhzProtocolDecoderAERFOtros.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 */
void subghz_protocol_decoder_aerf_otros_reset(void* context);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_aerf_otros_feed(void* context, bool level, uint32_t duration);

/**
 * Getting the hash sum of the last randomly received parcel.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 * @return hash Hash sum
 */
uint8_t subghz_protocol_decoder_aerf_otros_get_hash_data(void* context);

/**
 * Serialize data SubGhzProtocolDecoderAERFOtros.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @param preset The modulation on which the signal was received, SubGhzRadioPreset
 * @return status
 */
SubGhzProtocolStatus subghz_protocol_decoder_aerf_otros_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);

/**
 * Deserialize data SubGhzProtocolDecoderAERFOtros.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_decoder_aerf_otros_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderAERFOtros instance
 * @param output Resulting text
 */
void subghz_protocol_decoder_aerf_otros_get_string(void* context, FuriString* output);
