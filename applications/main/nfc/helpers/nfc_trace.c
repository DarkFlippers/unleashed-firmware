#include "nfc_trace.h"
#include "nfc_trace_pm3.h"

#include <furi.h>
#include <furi_hal_power.h>
#include <furi_hal_rtc.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define TAG "NfcTrace"

#define NFC_TRACE_FOLDER           EXT_PATH("nfc/.traces")
#define NFC_TRACE_SETTINGS_PATH    EXT_PATH("nfc/.debug.settings")
#define NFC_TRACE_SETTINGS_MAGIC   (0x54)
#define NFC_TRACE_SETTINGS_VERSION (1)
#define NFC_TRACE_NAME_TRIES       (10U)

// ~150 frames (an MFC 1K dump is ~5 KB): covers an SD write stall while the writer drains it
#define NFC_TRACE_STREAM_SIZE (4096U)
#define NFC_TRACE_MAX_RECORD \
    (sizeof(NfcTraceRecord) + NFC_TRACE_RECORD_MAX_DATA + NFC_TRACE_RECORD_MAX_DATA / 8U)
#define NFC_TRACE_OUT_SIZE     (1024U)
#define NFC_TRACE_POLL_MS      (100U)
#define NFC_TRACE_THREAD_STACK (2048U)

typedef struct {
    uint8_t mode;
} NfcTraceSettings;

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
    size_t written;
    bool write_failed;

    uint8_t record[NFC_TRACE_MAX_RECORD];
    uint8_t out[NFC_TRACE_OUT_SIZE];
    size_t out_len;
};

NfcTraceMode nfc_trace_mode_load(void) {
    // Most users never set it: a missing file must not log a load error
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const bool exists = storage_file_exists(storage, NFC_TRACE_SETTINGS_PATH);
    furi_record_close(RECORD_STORAGE);

    NfcTraceSettings settings = {};
    if(!exists ||
       !saved_struct_load(
           NFC_TRACE_SETTINGS_PATH,
           &settings,
           sizeof(settings),
           NFC_TRACE_SETTINGS_MAGIC,
           NFC_TRACE_SETTINGS_VERSION) ||
       settings.mode >= NfcTraceModeNum) {
        return NfcTraceModeOff;
    }
    return settings.mode;
}

bool nfc_trace_mode_save(NfcTraceMode mode) {
    furi_check(mode < NfcTraceModeNum);
    const NfcTraceSettings settings = {.mode = mode};
    return saved_struct_save(
        NFC_TRACE_SETTINGS_PATH,
        &settings,
        sizeof(settings),
        NFC_TRACE_SETTINGS_MAGIC,
        NFC_TRACE_SETTINGS_VERSION);
}

// Runs in the NFC worker, which must be back for the next reader frame: copy and go, never wait
static void nfc_trace_writer_callback(const NfcTraceEvent* event, void* context) {
    NfcTraceWriter* instance = context;

    NfcTraceRecordType type;
    switch(event->type) {
    case NfcTraceEventTypeRx:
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
    const size_t len = (bits + 7U) / 8U;
    if(len > NFC_TRACE_RECORD_MAX_DATA) {
        instance->oversized++;
        return;
    }
    if(type == NfcTraceRecordTypeReaderFrame && instance->raw_rx_parity && !event->parity &&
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
        instance->dropped++;
    }
}

static void nfc_trace_writer_flush(NfcTraceWriter* instance) {
    if(!instance->out_len) return;
    if(!instance->write_failed) {
        const size_t written =
            storage_file_write(instance->file, instance->out, instance->out_len);
        instance->written += written;
        if(written != instance->out_len) {
            instance->write_failed = true;
            FURI_LOG_E(
                TAG,
                "Trace cut at %zu bytes: %s",
                instance->written,
                storage_file_get_error_desc(instance->file));
        }
    }
    instance->out_len = 0;
}

static void nfc_trace_writer_convert(NfcTraceWriter* instance) {
    if(instance->out_len + NFC_TRACE_PM3_MAX_OUTPUT > NFC_TRACE_OUT_SIZE) {
        nfc_trace_writer_flush(instance);
    }
    const size_t converted = nfc_trace_pm3_convert(
        &instance->pm3,
        (const NfcTraceRecord*)instance->record,
        &instance->record[sizeof(NfcTraceRecord)],
        &instance->out[instance->out_len],
        NFC_TRACE_OUT_SIZE - instance->out_len);
    if(!converted) instance->unconverted++;
    instance->out_len += converted;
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

static bool nfc_trace_protocol_is(NfcProtocol protocol, NfcProtocol base) {
    return protocol == base || nfc_protocol_has_parent(protocol, base);
}

// The `trace list -t` type that decodes the protocol, NULL if PM3 has none
static const char* nfc_trace_pm3_type(NfcProtocol protocol) {
    if(protocol == NfcProtocolMfClassic) return "mf";
    if(nfc_trace_protocol_is(protocol, NfcProtocolIso14443_3a)) return "14a";
    if(nfc_trace_protocol_is(protocol, NfcProtocolIso15693_3)) return "15";
    if(protocol == NfcProtocolFelica) return "felica";
    return NULL;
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

NfcTraceWriter* nfc_trace_writer_alloc(Nfc* nfc, const NfcDevice* device, bool raw_rx_parity) {
    furi_check(nfc);
    furi_check(device);

    const NfcProtocol protocol = nfc_device_get_protocol(device);
    const char* type = nfc_trace_pm3_type(protocol);
    if(!type) {
        FURI_LOG_I(TAG, "No PM3 decoder for %s", nfc_device_get_protocol_name(protocol));
        return NULL;
    }
    const bool iso14443a = nfc_trace_protocol_is(protocol, NfcProtocolIso14443_3a);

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

    nfc_trace_pm3_init(&instance->pm3, iso14443a);
    instance->raw_rx_parity = raw_rx_parity && iso14443a;

    instance->stream = furi_stream_buffer_alloc(NFC_TRACE_STREAM_SIZE, sizeof(NfcTraceRecord));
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

    FURI_LOG_I(TAG, "Tracing to %s", furi_string_get_cstr(instance->path));
    return instance;
}

void nfc_trace_writer_free(NfcTraceWriter* instance) {
    furi_check(instance);

    nfc_set_trace_callback(instance->nfc, NfcTraceFlagNone, NULL, NULL);
    furi_hal_power_insomnia_exit();

    instance->running = false;
    furi_thread_join(instance->thread);
    furi_thread_free(instance->thread);
    furi_stream_buffer_free(instance->stream);

    if(!storage_file_close(instance->file)) {
        FURI_LOG_E(TAG, "Close failed: %s", storage_file_get_error_desc(instance->file));
    }
    storage_file_free(instance->file);
    if(!instance->written) {
        storage_simply_remove(instance->storage, furi_string_get_cstr(instance->path));
    }

    if(instance->dropped) {
        FURI_LOG_W(TAG, "%lu frames lost: the SD card fell behind", instance->dropped);
    }
    if(instance->oversized + instance->unconverted) {
        FURI_LOG_W(
            TAG,
            "%lu frames left out: over %u bytes or not convertible",
            instance->oversized + instance->unconverted,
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
}
