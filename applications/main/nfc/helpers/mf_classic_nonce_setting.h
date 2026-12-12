/**
 * @file mf_classic_nonce_setting.h
 * @brief The NFC Settings choice of nonces for MIFARE Classic emulation.
 *
 * Built into the plugins that start a MIFARE Classic listener, the settings page and the CLI,
 * not into the app.
 */
#pragma once

#include <nfc/nfc_listener.h>
#include <nfc/protocols/mf_classic/mf_classic_listener.h>

#ifdef __cplusplus
extern "C" {
#endif

/** MF-3.2 / Gen1a static nonce: a valid LFSR nonce, as on real static nonce cards */
#define MF_CLASSIC_NONCE_SETTING_STATIC_DEFAULT (0x01200145U)

typedef struct {
    MfClassicListenerNonceMode mode;
    uint32_t static_nonce;
} MfClassicNonceSetting;

/** Reads the setting: Hard and the default static nonce if unset or unreadable. */
void mf_classic_nonce_setting_load(MfClassicNonceSetting* setting);

/** @return true if the setting was written */
bool mf_classic_nonce_setting_save(const MfClassicNonceSetting* setting);

const char* mf_classic_nonce_setting_mode_name(MfClassicListenerNonceMode mode);

/**
 * Loads the setting into a MIFARE Classic listener. Call before nfc_listener_start().
 *
 * @return the mode now in use
 */
MfClassicListenerNonceMode mf_classic_nonce_setting_apply(NfcListener* listener);

#ifdef __cplusplus
}
#endif
