/**
 * @file nfc_trace.h
 * @brief Emulation trace: frames exchanged with a reader, saved as Proxmark3 `.trace` files.
 *
 * Files go to /ext/nfc/.traces. On a PC: `trace load -f <file>` then `trace list -1 -t <type>`,
 * the type being the file name's suffix (mf, 14a, 15 or felica). A file with frames missing has
 * their number in its name, `-lost<n>` before the type, if the card had room for the rename.
 *
 * The app keeps only the setting and this loader: the writer is the nfc_trace plugin.
 */
#pragma once

#include <lib/nfc/nfc.h>
#include <lib/nfc/nfc_device.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NfcTraceModeOff,
    NfcTraceModeOn,
    NfcTraceModeOnReaderParity, /**< Also keep the reader's parity bits (experimental) */

    NfcTraceModeNum,
} NfcTraceMode;

/**
 * Reads the setting kept in the NFC Debug menu, Off if unset. It applies only while the system
 * Debug flag is set.
 */
NfcTraceMode nfc_trace_mode_load(void);

/** @return true if the setting was written */
bool nfc_trace_mode_save(NfcTraceMode mode);

typedef struct NfcTrace NfcTrace;

/**
 * Loads the nfc_trace plugin and starts tracing the emulation of a device. Call before the
 * listener starts: the trace callback can only be set on an Nfc that is not running.
 *
 * @param raw_rx_parity also keep the reader's parity bits (ISO14443-3A only)
 * @return the trace, or NULL if PM3 cannot decode the protocol, the plugin did not load or the
 *         file could not be created
 */
NfcTrace* nfc_trace_start(Nfc* nfc, const NfcDevice* device, bool raw_rx_parity);

/**
 * Stops tracing, closes the file (removed if nothing was saved) and unloads the plugin. Call
 * after the listener stopped.
 *
 * @return how many frames are missing from the file
 */
uint32_t nfc_trace_stop(NfcTrace* instance);

#ifdef __cplusplus
}
#endif
