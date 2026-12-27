/**
 * @file nfc_trace_plugin.h
 * @brief The nfc_trace plugin: a plugin, so the writer and PM3 converter use RAM only while
 * a trace is taken.
 */
#pragma once

#include <lib/nfc/nfc.h>
#include <lib/nfc/nfc_device.h>
#include <lib/nfc/protocols/nfc_protocol.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NFC_TRACE_PLUGIN_APP_ID "NfcTracePlugin"

/** Bump when NfcTracePlugin's layout, or its functions' signatures or meaning, change. */
#define NFC_TRACE_PLUGIN_API_VERSION 2

typedef struct NfcTraceWriter NfcTraceWriter;

static inline bool nfc_trace_protocol_is(NfcProtocol protocol, NfcProtocol base) {
    return protocol == base || nfc_protocol_has_parent(protocol, base);
}

/** The `trace list -t` type that decodes the protocol, also the file name suffix; NULL if none. */
static inline const char* nfc_trace_pm3_type(NfcProtocol protocol) {
    if(protocol == NfcProtocolMfClassic) return "mf";
    if(nfc_trace_protocol_is(protocol, NfcProtocolIso14443_3a)) return "14a";
    if(nfc_trace_protocol_is(protocol, NfcProtocolIso15693_3)) return "15";
    if(protocol == NfcProtocolFelica) return "felica";
    return NULL;
}

typedef struct {
    /**
     * Creates the trace file, starts the writer and sets the trace callback on nfc.
     *
     * @param raw_rx_parity also keep the reader's parity bits (ISO14443-3A only)
     * @return the writer, or NULL with nothing set up if PM3 cannot decode the protocol or the
     *         file could not be created
     */
    NfcTraceWriter* (*alloc)(Nfc* nfc, const NfcDevice* device, bool raw_rx_parity);

    /**
     * Stops the writer and closes the file, removing it if nothing was saved. Nothing may
     * run plugin code afterwards: the trace callback is cleared and the thread joined, as the
     * app unloads the plugin right after.
     *
     * @return how many frames are missing from the file. Its name tells it too, unless the SD card
     *         has no room to rename it
     */
    uint32_t (*free)(NfcTraceWriter* instance);
} NfcTracePlugin;

#ifdef __cplusplus
}
#endif
