#include "nfc_trace_pm3.h"

#include <string.h>

// The cycle counter runs at the 64 MHz core clock; PM3 counts 13.56 MHz carrier periods
#define NFC_TRACE_PM3_CYCLES_PER_MS (64000)
#define NFC_TRACE_PM3_FC_NUM        (339U)
#define NFC_TRACE_PM3_FC_DEN        (1600U)

// Room before the first record for the frame start and the synthesized anticollision
#define NFC_TRACE_PM3_ORIGIN_MARGIN (1LL << 21)

#define NFC_TRACE_PM3_HEADER_SIZE   (8U)
#define NFC_TRACE_PM3_MAX_DURATION  (0xFFFFU)
#define NFC_TRACE_PM3_FC_PER_BIT    (128U)
#define NFC_TRACE_PM3_CASCADE_TAG   (0x88)
#define NFC_TRACE_PM3_SAK_CASCADE   (0x04)
#define NFC_TRACE_PM3_WUPA          (0x52)
#define NFC_TRACE_PM3_NVB_ANTICOLL  (0x20)
#define NFC_TRACE_PM3_NVB_SELECT    (0x70)
#define NFC_TRACE_PM3_SEL_CL1       (0x93)
#define NFC_TRACE_PM3_MAX_SYNTH_LEN (9U)

// ISO15693 reply at the high data rate, the only one the Flipper sends. PM3 counts the whole SOF
// and EOF, but the silence that opens the one and closes the other is not transmitted
#define NFC_TRACE_PM3_15_DURATION_UNIT (32U)
#define NFC_TRACE_PM3_15_FC_PER_BYTE   (4096U)
#define NFC_TRACE_PM3_15_FC_SOF_EOF    (4096U)
#define NFC_TRACE_PM3_15_FC_SILENCE    (768U)

static size_t nfc_trace_pm3_bytes(size_t bits) {
    return (bits + 7U) / 8U;
}

size_t nfc_trace_record_payload_size(const NfcTraceRecord* record) {
    const size_t len = nfc_trace_pm3_bytes(record->bits);
    const bool parity = record->flags & NFC_TRACE_RECORD_FLAG_PARITY;
    return len + (parity ? nfc_trace_pm3_bytes(len) : 0);
}

void nfc_trace_pm3_init(NfcTracePm3* ctx, NfcTracePm3Tech tech) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->tech = tech;
}

static uint8_t nfc_trace_pm3_odd_parity(uint8_t byte) {
    byte ^= byte >> 4;
    byte ^= byte >> 2;
    byte ^= byte >> 1;
    return !(byte & 1U);
}

static uint16_t nfc_trace_pm3_crc_a(const uint8_t* data, size_t len) {
    uint16_t crc = 0x6363;
    for(size_t i = 0; i < len; i++) {
        uint8_t b = data[i] ^ (uint8_t)crc;
        b ^= b << 4;
        crc = (crc >> 8) ^ ((uint16_t)b << 8) ^ ((uint16_t)b << 3) ^ (b >> 4);
    }
    return crc;
}

static int64_t nfc_trace_pm3_unwrap(NfcTracePm3* ctx, uint32_t cycles, uint32_t tick) {
    if(ctx->started) {
        const int64_t period = 1LL << 32;
        int64_t delta = (int32_t)(cycles - ctx->last_end);
        const int64_t expected =
            (int64_t)(uint32_t)(tick - ctx->last_tick) * NFC_TRACE_PM3_CYCLES_PER_MS;
        // The 32-bit counter wraps every 67 s: the millisecond tick says how many periods it lost
        delta += ((expected - delta + period / 2) / period) * period;
        ctx->end += delta;
    }
    ctx->started = true;
    ctx->last_end = cycles;
    ctx->last_tick = tick;
    return ctx->end;
}

// The first record ends at the margin, so what came before it still has room
static uint32_t nfc_trace_pm3_to_fc(int64_t cycles) {
    int64_t rel = cycles + NFC_TRACE_PM3_ORIGIN_MARGIN;
    if(rel < 0) rel = 0;
    return (uint32_t)((uint64_t)rel * NFC_TRACE_PM3_FC_NUM / NFC_TRACE_PM3_FC_DEN);
}

static uint32_t nfc_trace_pm3_nominal_fc(size_t bits, bool tag) {
    // Every full byte is followed by its parity bit; a start bit opens the frame, and PM3 ends
    // a reader frame 32 fc early
    const size_t on_air = (bits < 8U) ? bits : (bits / 8U) * 9U + bits % 8U;
    return on_air * NFC_TRACE_PM3_FC_PER_BIT + (tag ? 128U : 96U);
}

static size_t nfc_trace_pm3_put(
    const NfcTracePm3* ctx,
    uint8_t* out,
    size_t out_size,
    uint32_t timestamp,
    uint32_t duration,
    bool response,
    const uint8_t* data,
    size_t bits,
    const uint8_t* parity) {
    const size_t len = nfc_trace_pm3_bytes(bits);
    const size_t parity_len = nfc_trace_pm3_bytes(len);
    const size_t size = NFC_TRACE_PM3_HEADER_SIZE + len + parity_len;
    if(len == 0 || len > 0x7FFFU || size > out_size) return 0;

    if(duration > NFC_TRACE_PM3_MAX_DURATION) duration = NFC_TRACE_PM3_MAX_DURATION;
    const uint16_t len_field = (uint16_t)len | (response ? 0x8000U : 0U);

    out[0] = timestamp & 0xFF;
    out[1] = (timestamp >> 8) & 0xFF;
    out[2] = (timestamp >> 16) & 0xFF;
    out[3] = (timestamp >> 24) & 0xFF;
    out[4] = duration & 0xFF;
    out[5] = (duration >> 8) & 0xFF;
    out[6] = len_field & 0xFF;
    out[7] = len_field >> 8;
    memcpy(&out[NFC_TRACE_PM3_HEADER_SIZE], data, len);

    uint8_t* out_parity = &out[NFC_TRACE_PM3_HEADER_SIZE + len];
    memset(out_parity, 0, parity_len);
    if(ctx->tech == NfcTracePm3TechIso14443a && bits >= 8U) {
        for(size_t i = 0; i < len; i++) {
            const uint8_t bit = parity ? ((parity[i / 8U] >> (i % 8U)) & 1U) :
                                         nfc_trace_pm3_odd_parity(data[i]);
            out_parity[i / 8U] |= bit << (7U - i % 8U);
        }
    }

    return size;
}

typedef struct {
    const NfcTracePm3* ctx;
    uint8_t* out;
    size_t out_size;
    size_t written;
    uint32_t timestamp;
    bool failed;
} NfcTracePm3Synth;

// Zero duration marks a frame as synthesized (PM3 shows End == Start), except a short frame:
// PM3 reads its bit count from the duration
static void nfc_trace_pm3_synth(
    NfcTracePm3Synth* synth,
    bool response,
    const uint8_t* data,
    size_t bits,
    bool append_crc) {
    uint8_t frame[NFC_TRACE_PM3_MAX_SYNTH_LEN];
    const size_t len = nfc_trace_pm3_bytes(bits);
    memcpy(frame, data, len);
    if(append_crc) {
        const uint16_t crc = nfc_trace_pm3_crc_a(data, len);
        frame[len] = crc & 0xFF;
        frame[len + 1U] = crc >> 8;
        bits += 16U;
    }
    const uint32_t duration = (bits < 8U) ? nfc_trace_pm3_nominal_fc(bits, response) : 0;
    const size_t size = nfc_trace_pm3_put(
        synth->ctx,
        &synth->out[synth->written],
        synth->out_size - synth->written,
        synth->timestamp,
        duration,
        response,
        frame,
        bits,
        NULL);
    if(!size) synth->failed = true;
    synth->written += size;
    synth->timestamp += duration + 1U;
}

size_t nfc_trace_record_frames(const NfcTraceRecord* record) {
    if(record->type != NfcTraceRecordTypeActivated) return 1U;
    // WUPA and ATQA, then four frames per cascade level
    return (record->bits / 8U == 4U + 3U) ? 6U : 10U;
}

static size_t nfc_trace_pm3_activation(
    NfcTracePm3* ctx,
    const NfcTraceRecord* record,
    const uint8_t* payload,
    uint8_t* out,
    size_t out_size) {
    const size_t uid_len = record->bits / 8U - 3U;
    if(ctx->tech != NfcTracePm3TechIso14443a || record->bits % 8U ||
       (uid_len != 4U && uid_len != 7U))
        return 0;

    const uint8_t* uid = payload;
    const uint8_t* atqa = &payload[uid_len];
    const uint8_t sak = payload[uid_len + 2U];
    const size_t levels = (uid_len == 4U) ? 1U : 2U;

    // One carrier period apart, ending where the chip reported activation
    const uint32_t activated =
        nfc_trace_pm3_to_fc(nfc_trace_pm3_unwrap(ctx, record->end, record->tick));
    const uint32_t span = 2U + 4U * levels + nfc_trace_pm3_nominal_fc(7U, false);
    NfcTracePm3Synth synth = {
        .ctx = ctx,
        .out = out,
        .out_size = out_size,
        .timestamp = activated > span ? activated - span : 0,
    };

    // REQA or WUPA cannot be told apart from here
    const uint8_t wupa = NFC_TRACE_PM3_WUPA;
    nfc_trace_pm3_synth(&synth, false, &wupa, 7U, false);
    nfc_trace_pm3_synth(&synth, true, atqa, 16U, false);

    for(size_t level = 0; level < levels; level++) {
        const bool last = (level == levels - 1U);
        uint8_t part[5];
        if(last) {
            memcpy(part, &uid[level * 3U], 4);
        } else {
            part[0] = NFC_TRACE_PM3_CASCADE_TAG;
            memcpy(&part[1], &uid[level * 3U], 3);
        }
        part[4] = part[0] ^ part[1] ^ part[2] ^ part[3];

        const uint8_t sel = NFC_TRACE_PM3_SEL_CL1 + 2U * level;
        const uint8_t anticoll[] = {sel, NFC_TRACE_PM3_NVB_ANTICOLL};
        nfc_trace_pm3_synth(&synth, false, anticoll, 16U, false);
        nfc_trace_pm3_synth(&synth, true, part, 40U, false);

        uint8_t select[7] = {sel, NFC_TRACE_PM3_NVB_SELECT};
        memcpy(&select[2], part, sizeof(part));
        nfc_trace_pm3_synth(&synth, false, select, 56U, true);

        // Same SAKs the HAL loads into the chip's passive target memory
        const uint8_t level_sak = last ? (sak & ~NFC_TRACE_PM3_SAK_CASCADE) :
                                         NFC_TRACE_PM3_SAK_CASCADE;
        nfc_trace_pm3_synth(&synth, true, &level_sak, 8U, true);
    }

    return synth.failed ? 0 : synth.written;
}

size_t nfc_trace_pm3_convert(
    NfcTracePm3* ctx,
    const NfcTraceRecord* record,
    const uint8_t* payload,
    uint8_t* out,
    size_t out_size) {
    if(record->type == NfcTraceRecordTypeActivated) {
        return nfc_trace_pm3_activation(ctx, record, payload, out, out_size);
    }
    if(record->type != NfcTraceRecordTypeReaderFrame &&
       record->type != NfcTraceRecordTypeTagFrame) {
        return 0;
    }

    const bool response = (record->type == NfcTraceRecordTypeTagFrame);
    const size_t len = nfc_trace_pm3_bytes(record->bits);
    const uint8_t* parity = (record->flags & NFC_TRACE_RECORD_FLAG_PARITY) ? &payload[len] : NULL;

    const int64_t end_cycles = nfc_trace_pm3_unwrap(ctx, record->end, record->tick);
    uint32_t end = nfc_trace_pm3_to_fc(end_cycles);
    uint32_t duration =
        end - nfc_trace_pm3_to_fc(end_cycles - (uint32_t)(record->end - record->start));
    uint32_t duration_unit = 1U;

    // Where a frame's end is the reliable timestamp, its start follows from the length
    if(ctx->tech == NfcTracePm3TechIso14443a) {
        duration = nfc_trace_pm3_nominal_fc(record->bits, response);
    } else if(ctx->tech == NfcTracePm3TechIso15693) {
        duration_unit = NFC_TRACE_PM3_15_DURATION_UNIT;
        if(response) {
            duration = len * NFC_TRACE_PM3_15_FC_PER_BYTE + NFC_TRACE_PM3_15_FC_SOF_EOF;
            end += NFC_TRACE_PM3_15_FC_SILENCE;
        }
    }

    const uint32_t units = (duration + duration_unit / 2U) / duration_unit;
    duration = units * duration_unit;
    const uint32_t start = end > duration ? end - duration : 0;

    return nfc_trace_pm3_put(
        ctx, out, out_size, start, units, response, payload, record->bits, parity);
}
