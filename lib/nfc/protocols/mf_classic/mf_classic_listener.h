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

/** Which nonces (nT) the emulated card sends on AUTH. */
typedef enum {
    MfClassicListenerNonceModeHard, /**< Random, like a hardened card (default) */
    MfClassicListenerNonceModeWeak, /**< 16-bit LFSR PRNG, like an original MIFARE Classic */
    MfClassicListenerNonceModeStatic, /**< The same first nonce every time */
    MfClassicListenerNonceModeStaticEncrypted, /**< Nested nonce fixed per sector and key */

    MfClassicListenerNonceModeNum,
} MfClassicListenerNonceMode;

/** Distance between consecutive nonces in the LFSR modes, as on real compatible cards */
#define MF_CLASSIC_LISTENER_NONCE_DISTANCE (160U)

/**
 * @brief Set which nonces the listener sends. Call before nfc_listener_start().
 *
 * - Weak: each nonce is the previous one moved MF_CLASSIC_LISTENER_NONCE_DISTANCE LFSR steps.
 * - Static: every AUTH that is not nested gets static_nonce, a nested AUTH the next LFSR nonce
 *   at MF_CLASSIC_LISTENER_NONCE_DISTANCE.
 * - StaticEncrypted: first AUTHs as Weak; a nested AUTH gets a nonce derived from the UID, the
 *   sector and its key (Fudan FM11RF08S), so the same key always gets the same encrypted nonce.
 *
 * @param[in] instance pointer to the listener, from nfc_listener_get_instance().
 * @param[in] mode nonce mode.
 * @param[in] static_nonce first nonce in MfClassicListenerNonceModeStatic, ignored otherwise.
 */
void mf_classic_listener_set_nonce_mode(
    MfClassicListener* instance,
    MfClassicListenerNonceMode mode,
    uint32_t static_nonce);

#ifdef __cplusplus
}
#endif
