#include <furi.h>
#include <toolbox/protocols/protocol.h>
#include <lfrfid/tools/fsk_demod.h>
#include <lfrfid/tools/fsk_osc.h>
#include "lfrfid_protocols.h"
#include <bit_lib/bit_lib.h>

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define AVID_PREAMBLE_SIZE 2
#define AVID_FRAME_SIZE    10

#define AVID_ENCODED_DATA_SIZE (AVID_PREAMBLE_SIZE + AVID_FRAME_SIZE + AVID_PREAMBLE_SIZE)
#define AVID_ENCODED_BIT_SIZE  ((AVID_PREAMBLE_SIZE + AVID_FRAME_SIZE) * 8)

// lead, hi1, lo1, hi2, lo2, mid, hi3, lo3
#define AVID_DECODED_DATA_SIZE (8)

#define AVID_PREAMBLE_0 0x5F
#define AVID_PREAMBLE_1 0x81

// Self-inverse substitution table: avid_table[avid_table[x]] == x
// Recovered from tag reads, no generator found
static const uint8_t avid_table[256] = {
    0xA4, 0x89, 0xB5, 0xA9, 0x79, 0x88, 0xA3, 0x33, 0xCB, 0xB4, 0x3D, 0x37, 0xED, 0xBF, 0xDE, 0x22,
    0xBE, 0xC6, 0x3A, 0x3C, 0x41, 0x74, 0x4D, 0x42, 0x6E, 0xAF, 0xFF, 0xA7, 0xEB, 0xE0, 0x85, 0xA8,
    0x96, 0x50, 0x0F, 0x97, 0xB0, 0x73, 0x60, 0x67, 0xFE, 0x91, 0x8E, 0x95, 0xEA, 0xE3, 0x3B, 0x76,
    0x5A, 0x8B, 0x90, 0x07, 0xF3, 0x8A, 0x40, 0x0B, 0xC4, 0x84, 0x12, 0x2E, 0x13, 0x0A, 0xE9, 0x56,
    0x36, 0x14, 0x17, 0xC0, 0x94, 0xE4, 0xE1, 0x81, 0x6B, 0xD1, 0x7F, 0x7A, 0xB2, 0x16, 0xCE, 0xE6,
    0x21, 0xAC, 0xF7, 0x64, 0xBB, 0x86, 0x3F, 0xFD, 0xB3, 0x8D, 0x30, 0xC1, 0x65, 0xC8, 0x68, 0xB7,
    0x26, 0xD7, 0xFC, 0x9E, 0x53, 0x5C, 0x82, 0x27, 0x5E, 0xDA, 0xBD, 0x48, 0x92, 0xB6, 0x18, 0xA0,
    0xCD, 0x93, 0xB9, 0x25, 0x15, 0xAE, 0x2F, 0xD4, 0xD6, 0x04, 0x4B, 0xFA, 0x8F, 0x99, 0xE7, 0x4A,
    0xD5, 0x47, 0x66, 0xBC, 0x39, 0x1E, 0x55, 0x9B, 0x05, 0x01, 0x35, 0x31, 0xF4, 0x59, 0x2A, 0x7C,
    0x32, 0x29, 0x6C, 0x71, 0x44, 0x2B, 0x20, 0x23, 0xAB, 0x7D, 0xD9, 0x87, 0xD3, 0xDC, 0x63, 0xFB,
    0x6F, 0xEC, 0xC3, 0x06, 0x00, 0xD0, 0xB1, 0x1B, 0x1F, 0x03, 0xE8, 0x98, 0x51, 0xD2, 0x75, 0x19,
    0x24, 0xA6, 0x4C, 0x58, 0x09, 0x02, 0x6D, 0x5F, 0xCA, 0x72, 0xDB, 0x54, 0x83, 0x6A, 0x10, 0x0D,
    0x43, 0x5B, 0xEE, 0xA2, 0x38, 0xD8, 0x11, 0xDF, 0x5D, 0xCC, 0xB8, 0x08, 0xC9, 0x70, 0x4E, 0xE2,
    0xA5, 0x49, 0xAD, 0x9C, 0x77, 0x80, 0x78, 0x61, 0xC5, 0x9A, 0x69, 0xBA, 0x9D, 0xE5, 0x0E, 0xC7,
    0x1D, 0x46, 0xCF, 0x2D, 0x45, 0xDD, 0x4F, 0x7E, 0xAA, 0x3E, 0x2C, 0x1C, 0xA1, 0x0C, 0xC2, 0xF2,
    0xF8, 0xF9, 0xEF, 0x34, 0x8C, 0xF6, 0xF5, 0x52, 0xF0, 0xF1, 0x7B, 0x9F, 0x62, 0x57, 0x28, 0x1A,
};

typedef struct {
    FSKDemod* fsk_demod;
} ProtocolAvidDecoder;

typedef struct {
    FSKOsc* fsk_osc;
    uint8_t encoded_index;
    uint32_t pulse;
} ProtocolAvidEncoder;

typedef struct {
    ProtocolAvidDecoder decoder;
    ProtocolAvidEncoder encoder;
    uint8_t encoded_data[AVID_ENCODED_DATA_SIZE];
    uint8_t data[AVID_DECODED_DATA_SIZE];
} ProtocolAvid;

ProtocolAvid* protocol_avid_alloc(void) {
    ProtocolAvid* protocol = malloc(sizeof(ProtocolAvid));
    protocol->decoder.fsk_demod = fsk_demod_alloc(MIN_TIME, 6, MAX_TIME, 5);
    protocol->encoder.fsk_osc = fsk_osc_alloc(8, 10, 50);

    return protocol;
}

void protocol_avid_free(ProtocolAvid* protocol) {
    fsk_demod_free(protocol->decoder.fsk_demod);
    fsk_osc_free(protocol->encoder.fsk_osc);
    free(protocol);
}

uint8_t* protocol_avid_get_data(ProtocolAvid* protocol) {
    return protocol->data;
}

void protocol_avid_decoder_start(ProtocolAvid* protocol) {
    memset(protocol->encoded_data, 0, AVID_ENCODED_DATA_SIZE);
}

// CRC-16/ARC over the second preamble byte and the record
static uint16_t protocol_avid_crc(const uint8_t* data) {
    uint8_t message[1 + AVID_DECODED_DATA_SIZE];
    message[0] = AVID_PREAMBLE_1;
    memcpy(message + 1, data, AVID_DECODED_DATA_SIZE);
    return bit_lib_crc16(message, sizeof(message), 0x8005, 0x0000, true, true, 0x0000);
}

static bool protocol_avid_decode(const uint8_t* from, uint8_t* to) {
    uint8_t plain[AVID_FRAME_SIZE];
    for(size_t i = 0; i < AVID_FRAME_SIZE; i++) {
        plain[i] = avid_table[(uint8_t)(from[AVID_PREAMBLE_SIZE + i] + i)] - i;
    }

    // last byte is the key, added to every other byte
    uint8_t key = plain[9];
    for(size_t i = 0; i < AVID_FRAME_SIZE - 1; i++) {
        plain[i] -= key;
    }

    if(plain[0] > 1) return false;
    if(protocol_avid_crc(plain) != (((uint16_t)plain[8] << 8) | key)) return false;

    memcpy(to, plain, AVID_DECODED_DATA_SIZE); //-V1086
    return true;
}

static bool protocol_avid_can_be_decoded(const uint8_t* data) {
    if(data[0] != AVID_PREAMBLE_0 || data[1] != AVID_PREAMBLE_1 || data[12] != AVID_PREAMBLE_0 ||
       data[13] != AVID_PREAMBLE_1) {
        return false;
    }

    uint8_t decoded_data[AVID_DECODED_DATA_SIZE];
    return protocol_avid_decode(data, decoded_data);
}

bool protocol_avid_decoder_feed(ProtocolAvid* protocol, bool level, uint32_t duration) {
    bool value;
    uint32_t count;
    bool result = false;

    fsk_demod_feed(protocol->decoder.fsk_demod, level, duration, &value, &count);
    if(count > 0) {
        for(size_t i = 0; i < count; i++) {
            bit_lib_push_bit(protocol->encoded_data, AVID_ENCODED_DATA_SIZE, value);
            if(protocol_avid_can_be_decoded(protocol->encoded_data)) {
                protocol_avid_decode(protocol->encoded_data, protocol->data);
                result = true;
            }
        }
    }

    return result;
}

static void protocol_avid_encode(ProtocolAvid* protocol) {
    uint16_t crc = protocol_avid_crc(protocol->data);
    uint8_t key = crc & 0xFF;

    uint8_t plain[AVID_FRAME_SIZE];
    memcpy(plain, protocol->data, AVID_DECODED_DATA_SIZE);
    plain[8] = crc >> 8;
    plain[9] = 0;

    protocol->encoded_data[0] = AVID_PREAMBLE_0;
    protocol->encoded_data[1] = AVID_PREAMBLE_1;
    for(size_t i = 0; i < AVID_FRAME_SIZE; i++) {
        protocol->encoded_data[AVID_PREAMBLE_SIZE + i] =
            avid_table[(uint8_t)(plain[i] + key + i)] - i;
    }
}

bool protocol_avid_encoder_start(ProtocolAvid* protocol) {
    protocol->encoder.encoded_index = 0;
    protocol->encoder.pulse = 0;
    protocol_avid_encode(protocol);

    return true;
}

LevelDuration protocol_avid_encoder_yield(ProtocolAvid* protocol) {
    bool level = 0;
    uint32_t duration = 0;

    // if pulse is zero, we need to output high, otherwise we need to output low
    if(protocol->encoder.pulse == 0) {
        // get bit
        uint8_t bit = bit_lib_get_bit(protocol->encoded_data, protocol->encoder.encoded_index);

        // get pulse from oscillator
        bool advance = fsk_osc_next(protocol->encoder.fsk_osc, bit, &duration);

        if(advance) {
            bit_lib_increment_index(protocol->encoder.encoded_index, AVID_ENCODED_BIT_SIZE);
        }

        // duration diveded by 2 because we need to output high and low
        duration = duration / 2;
        protocol->encoder.pulse = duration;
        level = true;
    } else {
        // output low half and reset pulse
        duration = protocol->encoder.pulse;
        protocol->encoder.pulse = 0;
        level = false;
    }

    return level_duration_make(level, duration);
}

bool protocol_avid_write_data(ProtocolAvid* protocol, void* data) {
    LFRFIDWriteRequest* request = (LFRFIDWriteRequest*)data;
    bool result = false;

    protocol_avid_encoder_start(protocol);

    if(request->write_type == LFRFIDWriteTypeT5577) {
        request->t5577.block[0] = LFRFID_T5577_MODULATION_FSK2a | LFRFID_T5577_BITRATE_RF_50 |
                                  (3 << LFRFID_T5577_MAXBLOCK_SHIFT);
        request->t5577.block[1] = bit_lib_get_bits_32(protocol->encoded_data, 0, 32);
        request->t5577.block[2] = bit_lib_get_bits_32(protocol->encoded_data, 32, 32);
        request->t5577.block[3] = bit_lib_get_bits_32(protocol->encoded_data, 64, 32);
        request->t5577.blocks_to_write = 4;
        result = true;
    }
    return result;
}

// Real tags only use hi 0-3 and lo 0-127. For anything else this matches what an
// online AVID decoder shows: top bit of each byte dropped, last three digits
static uint16_t protocol_avid_group(uint8_t hi, uint8_t lo) {
    return (((hi & 0x7F) << 8) | (lo & 0x7F)) % 1000;
}

void protocol_avid_render_data(ProtocolAvid* protocol, FuriString* result) {
    uint8_t* data = protocol->data;
    furi_string_printf(
        result,
        "AVID*%03u*%03u*%03u",
        protocol_avid_group(data[1], data[2]),
        protocol_avid_group(data[3], data[4]),
        protocol_avid_group(data[6], data[7]));
}

const ProtocolBase protocol_avid = {
    .name = "AVID",
    .manufacturer = "AVID",
    .data_size = AVID_DECODED_DATA_SIZE,
    .features = LFRFIDFeatureASK,
    .validate_count = 3,
    .alloc = (ProtocolAlloc)protocol_avid_alloc,
    .free = (ProtocolFree)protocol_avid_free,
    .get_data = (ProtocolGetData)protocol_avid_get_data,
    .decoder =
        {
            .start = (ProtocolDecoderStart)protocol_avid_decoder_start,
            .feed = (ProtocolDecoderFeed)protocol_avid_decoder_feed,
        },
    .encoder =
        {
            .start = (ProtocolEncoderStart)protocol_avid_encoder_start,
            .yield = (ProtocolEncoderYield)protocol_avid_encoder_yield,
        },
    .render_data = (ProtocolRenderData)protocol_avid_render_data,
    .render_brief_data = (ProtocolRenderData)protocol_avid_render_data,
    .write_data = (ProtocolWriteData)protocol_avid_write_data,
};
