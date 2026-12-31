#pragma once

#include "base.h"
#include "public_api.h"

#define SUBGHZ_PROTOCOL_BIN_RAW_NAME "BinRAW"

// One free block of this size holds all that the encoder allocates
#define SUBGHZ_PROTOCOL_BIN_RAW_TX_BLOCK 11008

typedef struct SubGhzProtocolDecoderBinRAW SubGhzProtocolDecoderBinRAW;
typedef struct SubGhzProtocolEncoderBinRAW SubGhzProtocolEncoderBinRAW;

extern const SubGhzProtocolDecoder subghz_protocol_bin_raw_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_bin_raw_encoder;
extern const SubGhzProtocol subghz_protocol_bin_raw;

/**
 * Allocate SubGhzProtocolEncoderBinRAW.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderBinRAW* pointer to a SubGhzProtocolEncoderBinRAW instance
 */
void* subghz_protocol_encoder_bin_raw_alloc(SubGhzEnvironment* environment);

/**
 * Free SubGhzProtocolEncoderBinRAW.
 * @param context Pointer to a SubGhzProtocolEncoderBinRAW instance
 */
void subghz_protocol_encoder_bin_raw_free(void* context);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderBinRAW instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_encoder_bin_raw_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Allocate SubGhzProtocolDecoderBinRAW.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderBinRAW* pointer to a SubGhzProtocolDecoderBinRAW instance
 */
void* subghz_protocol_decoder_bin_raw_alloc(SubGhzEnvironment* environment);

/**
 * Free SubGhzProtocolDecoderBinRAW.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 */
void subghz_protocol_decoder_bin_raw_free(void* context);

/**
 * Reset decoder SubGhzProtocolDecoderBinRAW.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 */
void subghz_protocol_decoder_bin_raw_reset(void* context);

/**
 * Take the capture buffers now. Without this the first capture takes them, if they still
 * fit by then.
 * @param instance Pointer to a SubGhzProtocolDecoderBinRAW instance
 * @return false if the heap has no room for them
 */
bool subghz_protocol_decoder_bin_raw_take_capture(SubGhzProtocolDecoderBinRAW* instance);

/**
 * Free the 8k capture buffer, the next capture takes it again if it fits. The 2k one for the
 * decoded signal stays: opening a signal from the history needs it, with a heap that may be full.
 * Stop the receiver first, its thread writes to the capture buffer.
 * @param instance Pointer to a SubGhzProtocolDecoderBinRAW instance
 */
void subghz_protocol_decoder_bin_raw_free_capture(SubGhzProtocolDecoderBinRAW* instance);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_bin_raw_feed(void* context, bool level, uint32_t duration);

/**
 * Getting the hash sum of the last randomly received parcel.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 * @return hash Hash sum
 */
uint8_t subghz_protocol_decoder_bin_raw_get_hash_data(void* context);

/**
 * Serialize data SubGhzProtocolDecoderBinRAW.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @param preset The modulation on which the signal was received, SubGhzRadioPreset
 * @return status
 */
SubGhzProtocolStatus subghz_protocol_decoder_bin_raw_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);

/**
 * Deserialize data SubGhzProtocolDecoderBinRAW.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus
    subghz_protocol_decoder_bin_raw_deserialize(void* context, FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderBinRAW instance
 * @param output Resulting text
 */
void subghz_protocol_decoder_bin_raw_get_string(void* context, FuriString* output);
