/**
 * @file nfc_trace_pm3.h
 * @brief Emulation trace records and their conversion to the Proxmark3 `.trace` format.
 *
 * A PM3 `.trace` file is a headerless run of tracelog records: u32 timestamp, u16 duration
 * (both in carrier periods, 1/13.56 MHz, the duration of ISO15693 frames divided by 32), u15
 * length + isResponse bit, the data, then one parity bit per data byte (MSB first). Load it with
 * `trace load -f <file>` and view it with `trace list -1 -t mf` (or `-t 14a`, `-t 15`,
 * `-t felica`).
 *
 * Kept free of furi so the conversion can be compiled and checked on a PC.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NfcTraceRecordTypeReaderFrame, /**< Frame received from the reader. */
    NfcTraceRecordTypeTagFrame, /**< Frame sent by the Flipper. */
    NfcTraceRecordTypeActivated, /**< Anticollision done by the chip. Payload: UID (4 or 7 bytes), ATQA[2], SAK. */
} NfcTraceRecordType;

/** Payload carries per-byte parity after the data, in BitBuffer layout (LSB first). */
#define NFC_TRACE_RECORD_FLAG_PARITY (1U << 0)

/** One captured event, as queued by the NFC worker for the writer thread. */
typedef struct __attribute__((packed)) {
    uint8_t type; /**< NfcTraceRecordType */
    uint8_t flags; /**< NFC_TRACE_RECORD_FLAG_* */
    uint16_t bits; /**< Data bits, parity excluded */
    uint32_t start; /**< DWT cycles */
    uint32_t end; /**< DWT cycles */
    uint32_t tick; /**< furi_get_tick() when recorded: unwraps the 32-bit cycle counter */
} NfcTraceRecord;

/** Most data bytes a record may carry: a 256-byte reply and its CRC. */
#define NFC_TRACE_RECORD_MAX_DATA (258U)

/** Most payload bytes a record may carry: data and its parity. */
#define NFC_TRACE_RECORD_MAX_PAYLOAD \
    (NFC_TRACE_RECORD_MAX_DATA + (NFC_TRACE_RECORD_MAX_DATA + 7U) / 8U)

/** Most PM3 bytes one record converts to: header, data and parity (an activation is less). */
#define NFC_TRACE_PM3_MAX_OUTPUT (8U + NFC_TRACE_RECORD_MAX_PAYLOAD)

typedef enum {
    NfcTracePm3TechIso14443a,
    NfcTracePm3TechIso15693,
    NfcTracePm3TechFelica,
} NfcTracePm3Tech;

typedef struct {
    NfcTracePm3Tech tech;
    bool started;
    uint32_t last_end;
    uint32_t last_tick;
    int64_t end; /**< Unwrapped cycles of the last record's end, from the first one's */
} NfcTracePm3;

/** @return how many PM3 frames the record stands for: an activation is the whole anticollision */
size_t nfc_trace_record_frames(const NfcTraceRecord* record);

size_t nfc_trace_record_payload_size(const NfcTraceRecord* record);

void nfc_trace_pm3_init(NfcTracePm3* ctx, NfcTracePm3Tech tech);

/**
 * Converts one record to PM3 tracelog records.
 *
 * ISO14443-A frames and ISO15693 replies are placed by their end and given the nominal frame
 * duration; an activation becomes the anticollision frames the chip answered by itself, with zero
 * duration so they read as synthesized. Missing parity is filled with odd parity.
 *
 * @return bytes written to out, 0 if the record is malformed or out is too small
 */
size_t nfc_trace_pm3_convert(
    NfcTracePm3* ctx,
    const NfcTraceRecord* record,
    const uint8_t* payload,
    uint8_t* out,
    size_t out_size);

#ifdef __cplusplus
}
#endif
