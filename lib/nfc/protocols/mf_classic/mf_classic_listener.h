#pragma once

#include "mf_classic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MfClassicListener MfClassicListener;

typedef enum {
    MfClassicListenerEventTypeAuthContextPartCollected,
    MfClassicListenerEventTypeAuthContextFullCollected,
    /** The reader's key failed a plain auth: nt went out in the clear, so MFKey32 can use it */
    MfClassicListenerEventTypeAuthFailed,
    /** The reader's key failed a nested auth. Its nt reached the reader encrypted under the dump's
     * key for that sector, so the reader answered another nt and MFKey32 cannot use it */
    MfClassicListenerEventTypeNestedAuthFailed,
} MfClassicListenerEventType;

typedef union {
    MfClassicAuthContext auth_context;
} MfClassicListenerEventData;

typedef struct {
    MfClassicListenerEventType type;
    MfClassicListenerEventData* data;
} MfClassicListenerEvent;

/**
 * Which nonces (nT) the emulated card sends on AUTH.
 *
 * Append only: the NFC app stores the value in its settings, and Hard must stay 0, the default of
 * a listener nobody configured.
 */
typedef enum {
    MfClassicListenerNonceModeHard = 0, /**< Random, like a hardened card (default) */
    MfClassicListenerNonceModeWeak, /**< 16-bit LFSR PRNG, like an original MIFARE Classic */
    MfClassicListenerNonceModeStatic, /**< The same first nonce every time */
    MfClassicListenerNonceModeStaticEncrypted, /**< Nested nonce fixed per sector and key */

    MfClassicListenerNonceModeNum,
} MfClassicListenerNonceMode;

/**
 * LFSR steps from one nonce to the next. Fixed, unlike a card's free-running LFSR: 160 is the
 * nested distance of 01200145 static nonce cards and within Proxmark3's nested calibration range.
 */
#define MF_CLASSIC_LISTENER_NONCE_DISTANCE (160U)

/**
 * @brief Set which nonces the listener sends. Call before nfc_listener_start().
 *
 * - Weak: each nonce is the previous one moved MF_CLASSIC_LISTENER_NONCE_DISTANCE LFSR steps.
 * - Static: every AUTH that is not nested gets static_nonce, a nested AUTH the next LFSR nonce
 *   at MF_CLASSIC_LISTENER_NONCE_DISTANCE. A static_nonce ending in 0000 would stall the LFSR at
 *   0, so its nested AUTHs continue the previous chain instead.
 * - StaticEncrypted: AUTHs that are not nested as Weak; a nested AUTH gets a nonce fixed per
 *   sector and key, as on a Fudan FM11RF08S, so its encrypted nonce never changes. The card's
 *   per-sector seed is unknown: here it is derived from the CUID and sector.
 *
 * @param[in] instance pointer to the listener, from nfc_listener_get_instance().
 * @param[in] mode nonce mode.
 * @param[in] static_nonce nonce of every AUTH that is not nested in
 *                         MfClassicListenerNonceModeStatic, ignored otherwise.
 */
void mf_classic_listener_set_nonce_mode(
    MfClassicListener* instance,
    MfClassicListenerNonceMode mode,
    uint32_t static_nonce);

#ifdef __cplusplus
}
#endif
