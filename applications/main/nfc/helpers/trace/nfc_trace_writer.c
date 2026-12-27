#include "nfc_trace_plugin.h"
#include "nfc_trace_pm3.h"

#include <furi.h>
#include <furi_hal_power.h>
#include <furi_hal_rtc.h>
#include <flipper_application/flipper_application.h>
#include <storage/storage.h>

#define TAG "NfcTrace"

#define NFC_TRACE_FOLDER     EXT_PATH("nfc/.traces")
#define NFC_TRACE_NAME_TRIES (10U)

// Covers an SD write stall: ~150 to ~600 frames
#define NFC_TRACE_STREAM_SIZE_MIN (4U * 1024U)
#define NFC_TRACE_STREAM_SIZE_MAX (16U * 1024U)
// For what is allocated later, as a failed malloc reboots: the writer thread and the listener take
// ~20 KB, the MFC nonce log up to 7 KB, a remote screen (RPC) and leaving the emulation ~14 KB
#define NFC_TRACE_HEAP_RESERVE    (42U * 1024U)

#define NFC_TRACE_MAX_RECORD   (sizeof(NfcTraceRecord) + NFC_TRACE_RECORD_MAX_PAYLOAD)
#define NFC_TRACE_OUT_SIZE     (1024U)
#define NFC_TRACE_POLL_MS      (100U)
#define NFC_TRACE_THREAD_STACK (2048U)

struct NfcTraceWriter {
    Nfc* nfc;
    Storage* storage;
    File* file;
    FuriString* path;
    FuriStreamBuffer* stream;
    FuriThread* thread;
    NfcTracePm3 pm3;
    bool raw_rx_parity;

    volatile bool running;
    // Written by the NFC worker only
    volatile uint32_t dropped;
    volatile uint32_t oversized;
    volatile uint32_t no_parity;
    // Written by the writer thread only
    uint32_t unconverted;
    uint32_t converted_frames;
    uint32_t written_frames;
    size_t written;
    bool write_failed;

    uint8_t record[NFC_TRACE_MAX_RECORD];
    uint8_t out[NFC_TRACE_OUT_SIZE];
    size_t out_len;
};

// Runs in the NFC worker, which must be back for the next reader frame: copy and go, never wait
static void nfc_trace_writer_callback(const NfcTraceEvent* event, void* context) {
    NfcTraceWriter* instance = context;

    NfcTraceRecordType type;
    switch(event->type) {
    case NfcTraceEventTypeRx:
    case NfcTraceEventTypeRxUnanswered:
        type = NfcTraceRecordTypeReaderFrame;
        break;
    case NfcTraceEventTypeTx:
        type = NfcTraceRecordTypeTagFrame;
        break;
    case NfcTraceEventTypeActivated:
        type = NfcTraceRecordTypeActivated;
        break;
    default:
        return;
    }

    const size_t bits = bit_buffer_get_size(event->frame);
    // A lone ISO15693 EOF: the format has no record for it, so it is not a lost frame
    if(!bits) return;
    const size_t len = (bits + 7U) / 8U;
    if(len > NFC_TRACE_RECORD_MAX_DATA) {
        instance->oversized++;
        return;
    }
    // Unanswered frames come outside ACTIVE, where parity is never kept: not the Active* loss
    if(event->type == NfcTraceEventTypeRx && instance->raw_rx_parity && !event->parity &&
       bits >= 8U) {
        instance->no_parity++;
    }

    uint8_t buffer[NFC_TRACE_MAX_RECORD];
    NfcTraceRecord* record = (NfcTraceRecord*)buffer;
    record->type = type;
    record->flags = event->parity ? NFC_TRACE_RECORD_FLAG_PARITY : 0;
    record->bits = bits;
    record->start = event->start;
    record->end = event->end;
    record->tick = furi_get_tick();

    uint8_t* payload = &buffer[sizeof(NfcTraceRecord)];
    memcpy(payload, bit_buffer_get_data(event->frame), len);
    if(event->parity) memcpy(&payload[len], bit_buffer_get_parity(event->frame), (len + 7U) / 8U);

    const size_t size = sizeof(NfcTraceRecord) + nfc_trace_record_payload_size(record);
    // Single producer: a record either fits whole or is counted as lost
    if(furi_stream_buffer_spaces_available(instance->stream) < size ||
       furi_stream_buffer_send(instance->stream, buffer, size, 0) != size) {
        instance->dropped += nfc_trace_record_frames(record);
    }
}

static void nfc_trace_writer_flush(NfcTraceWriter* instance) {
    if(!instance->out_len) return;
    if(!instance->write_failed) {
        const size_t written =
            storage_file_write(instance->file, instance->out, instance->out_len);
        if(written == instance->out_len) {
            instance->written += written;
            instance->written_frames = instance->converted_frames;
        } else {
            instance->write_failed = true;
            FURI_LOG_E(
                TAG,
                "Trace cut at %zu bytes: %s",
                instance->written,
                storage_file_get_error_desc(instance->file));
            // End the file with a whole frame. Works on a full card, not after a disk error
            if(!storage_file_seek(instance->file, instance->written, true) ||
               !storage_file_truncate(instance->file)) {
                FURI_LOG_E(TAG, "Truncate failed");
            }
        }
    }
    instance->out_len = 0;
}

static void nfc_trace_writer_convert(NfcTraceWriter* instance) {
    if(instance->out_len + NFC_TRACE_PM3_MAX_OUTPUT > NFC_TRACE_OUT_SIZE) {
        nfc_trace_writer_flush(instance);
    }
    const NfcTraceRecord* record = (const NfcTraceRecord*)instance->record;
    const size_t converted = nfc_trace_pm3_convert(
        &instance->pm3,
        record,
        &instance->record[sizeof(NfcTraceRecord)],
        &instance->out[instance->out_len],
        NFC_TRACE_OUT_SIZE - instance->out_len);
    if(!converted) {
        instance->unconverted += nfc_trace_record_frames(record);
        return;
    }
    instance->out_len += converted;
    instance->converted_frames += nfc_trace_record_frames(record);
}

static int32_t nfc_trace_writer_thread(void* context) {
    NfcTraceWriter* instance = context;
    const NfcTraceRecord* record = (const NfcTraceRecord*)instance->record;
    uint8_t* payload = &instance->record[sizeof(NfcTraceRecord)];

    while(true) {
        // Read before the receive, so the records queued before the stop are drained
        const bool running = instance->running;
        // The worker queues whole records only, so a header is followed by its payload
        const size_t received = furi_stream_buffer_receive(
            instance->stream,
            instance->record,
            sizeof(NfcTraceRecord),
            running ? NFC_TRACE_POLL_MS : 0);
        if(received == sizeof(NfcTraceRecord)) {
            const size_t payload_size = nfc_trace_record_payload_size(record);
            if(payload_size) {
                furi_check(
                    furi_stream_buffer_receive(instance->stream, payload, payload_size, 0) ==
                    payload_size);
            }
            nfc_trace_writer_convert(instance);
        } else {
            // The reader went quiet: a good moment to write to the SD card
            nfc_trace_writer_flush(instance);
            if(!running) break;
        }
    }

    return 0;
}

static bool
    nfc_trace_writer_open(NfcTraceWriter* instance, const NfcDevice* device, const char* type) {
    DateTime datetime;
    furi_hal_rtc_get_datetime(&datetime);
    FuriString* base = furi_string_alloc_printf(
        "%s/%04u%02u%02u-%02u%02u%02u_",
        NFC_TRACE_FOLDER,
        datetime.year,
        datetime.month,
        datetime.day,
        datetime.hour,
        datetime.minute,
        datetime.second);
    size_t uid_len = 0;
    const uint8_t* uid = nfc_device_get_uid(device, &uid_len);
    for(size_t i = 0; i < uid_len; i++) {
        furi_string_cat_printf(base, "%02X", uid[i]);
    }

    storage_simply_mkdir(instance->storage, NFC_TRACE_FOLDER);
    bool opened = false;
    // Never truncate a trace taken in the same second
    for(uint32_t i = 0; i < NFC_TRACE_NAME_TRIES && !opened; i++) {
        furi_string_set(instance->path, base);
        if(i) furi_string_cat_printf(instance->path, "-%lu", i);
        furi_string_cat_printf(instance->path, "_%s.trace", type);
        opened = storage_file_open(
            instance->file, furi_string_get_cstr(instance->path), FSAM_WRITE, FSOM_CREATE_NEW);
        if(!opened && storage_file_get_error(instance->file) != FSE_EXIST) break;
    }
    furi_string_free(base);

    if(!opened) {
        FURI_LOG_E(
            TAG,
            "Cannot create %s: %s",
            furi_string_get_cstr(instance->path),
            storage_file_get_error_desc(instance->file));
    }
    return opened;
}

static NfcTracePm3Tech nfc_trace_writer_tech(NfcProtocol protocol) {
    if(nfc_trace_protocol_is(protocol, NfcProtocolIso14443_3a)) return NfcTracePm3TechIso14443a;
    if(nfc_trace_protocol_is(protocol, NfcProtocolIso15693_3)) return NfcTracePm3TechIso15693;
    return NfcTracePm3TechFelica;
}

static NfcTraceWriter* nfc_trace_writer_alloc(Nfc* nfc, const NfcDevice* device) {
    furi_check(nfc);
    furi_check(device);

    const NfcProtocol protocol = nfc_device_get_protocol(device);
    const char* type = nfc_trace_pm3_type(protocol);
    if(!type) return NULL;

    NfcTraceWriter* instance = malloc(sizeof(NfcTraceWriter));
    instance->nfc = nfc;
    instance->storage = furi_record_open(RECORD_STORAGE);
    instance->file = storage_file_alloc(instance->storage);
    instance->path = furi_string_alloc();

    if(!nfc_trace_writer_open(instance, device, type)) {
        storage_file_free(instance->file);
        furi_string_free(instance->path);
        furi_record_close(RECORD_STORAGE);
        free(instance);
        return NULL;
    }

    nfc_trace_pm3_init(&instance->pm3, nfc_trace_writer_tech(protocol));
    // Crypto1 encrypts the parity too, and PM3 needs it to decode a nested login. Elsewhere the
    // computed parity is the same, and the raw one leaves no room for long frames in the RX buffer
    instance->raw_rx_parity = protocol == NfcProtocolMfClassic;

    size_t stream_size = NFC_TRACE_STREAM_SIZE_MIN;
    // ISO15693 frames are slow enough for the smallest queue, and the listener takes up to 35 KB
    if(!nfc_trace_protocol_is(protocol, NfcProtocolIso15693_3)) {
        const size_t block = memmgr_heap_get_max_free_block();
        const size_t spare = block > NFC_TRACE_HEAP_RESERVE ? block - NFC_TRACE_HEAP_RESERVE : 0;
        stream_size = CLAMP(spare, NFC_TRACE_STREAM_SIZE_MAX, NFC_TRACE_STREAM_SIZE_MIN);
    }
    instance->stream = furi_stream_buffer_alloc(stream_size, sizeof(NfcTraceRecord));
    instance->running = true;
    instance->thread = furi_thread_alloc_ex(
        "NfcTraceWriter", NFC_TRACE_THREAD_STACK, nfc_trace_writer_thread, instance);
    furi_thread_set_priority(instance->thread, FuriThreadPriorityLow);
    furi_thread_start(instance->thread);

    // The cycle counter that times the frames stops in deep sleep
    furi_hal_power_insomnia_enter();
    nfc_set_trace_callback(
        nfc,
        instance->raw_rx_parity ? NfcTraceFlagIso14443aRawRxParity : NfcTraceFlagNone,
        nfc_trace_writer_callback,
        instance);

    FURI_LOG_I(
        TAG, "Tracing to %s, %zu B buffer", furi_string_get_cstr(instance->path), stream_size);
    return instance;
}

// 20261227-125512_DEADBEEF_mf.trace -> 20261227-125512_DEADBEEF-lost35_mf.trace
// Not with storage_common_rename(): on a full card it deletes the trace and keeps a cut copy
static void nfc_trace_writer_mark_lost(NfcTraceWriter* instance, uint32_t lost) {
    const char* path = furi_string_get_cstr(instance->path);
    const size_t type_pos = furi_string_search_rchar(instance->path, '_');
    FuriString* marked_path =
        furi_string_alloc_printf("%.*s-lost%lu%s", (int)type_pos, path, lost, &path[type_pos]);
    const char* marked = furi_string_get_cstr(marked_path);

    File* copy = storage_file_alloc(instance->storage);
    bool copied = false;
    if(storage_file_open(instance->file, path, FSAM_READ, FSOM_OPEN_EXISTING) &&
       storage_file_open(copy, marked, FSAM_WRITE, FSOM_CREATE_NEW)) {
        copied = storage_file_copy_to_file(instance->file, copy, instance->written);
        copied = storage_file_close(copy) && copied;
        storage_file_close(instance->file);
        storage_simply_remove(instance->storage, copied ? path : marked);
    }
    storage_file_free(copy);

    if(!copied) FURI_LOG_E(TAG, "Cannot rename to %s", marked);
    furi_string_free(marked_path);
}

static uint32_t nfc_trace_writer_free(NfcTraceWriter* instance) {
    furi_check(instance);

    nfc_set_trace_callback(instance->nfc, NfcTraceFlagNone, NULL, NULL);
    furi_hal_power_insomnia_exit();

    instance->running = false;
    furi_thread_join(instance->thread);
    furi_thread_free(instance->thread);
    furi_stream_buffer_free(instance->stream);

    if(!storage_file_close(instance->file)) {
        FURI_LOG_E(TAG, "Close failed: %s", storage_file_get_error_desc(instance->file));
        // The file gets its size on close: nothing in it can be relied on
        instance->written_frames = 0;
    }
    const uint32_t unwritten = instance->converted_frames - instance->written_frames;
    const uint32_t left_out = instance->oversized + instance->unconverted;
    const uint32_t lost = instance->dropped + unwritten + left_out;
    if(!instance->written) {
        storage_simply_remove(instance->storage, furi_string_get_cstr(instance->path));
    } else if(lost) {
        nfc_trace_writer_mark_lost(instance, lost);
    }
    storage_file_free(instance->file);

    if(lost) {
        FURI_LOG_W(
            TAG,
            "%lu frames lost: %lu as the SD card fell behind, %lu not written, "
            "%lu over %u bytes or not convertible",
            lost,
            instance->dropped,
            unwritten,
            left_out,
            NFC_TRACE_RECORD_MAX_DATA);
    }
    if(instance->no_parity) {
        FURI_LOG_W(
            TAG,
            "%lu reader frames carry computed parity: a WUPA woke the card from HALT",
            instance->no_parity);
    }
    FURI_LOG_I(TAG, "%zu bytes traced", instance->written);

    furi_string_free(instance->path);
    furi_record_close(RECORD_STORAGE);
    free(instance);
    return lost;
}

static const NfcTracePlugin nfc_trace_plugin = {
    .alloc = nfc_trace_writer_alloc,
    .free = nfc_trace_writer_free,
};

static const FlipperAppPluginDescriptor nfc_trace_plugin_descriptor = {
    .appid = NFC_TRACE_PLUGIN_APP_ID,
    .ep_api_version = NFC_TRACE_PLUGIN_API_VERSION,
    .entry_point = &nfc_trace_plugin,
};

const FlipperAppPluginDescriptor* nfc_trace_ep(void) {
    return &nfc_trace_plugin_descriptor;
}
