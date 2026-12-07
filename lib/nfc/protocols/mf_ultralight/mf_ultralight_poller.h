#pragma once

#include "mf_ultralight.h"
#include <lib/nfc/protocols/iso14443_3a/iso14443_3a_poller.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Frame waiting time the poller allows for a card's answer, in carrier cycles.
 *
 * ~50x the ISO14443-3A frame delay the stack passes by default, because a UL-C needs that long
 * to run its 3DES: the AUTHENTICATE frames time out outright under the default. Public so that
 * callers driving the poller through mf_ultralight_poller_send_frame() can use the same timing
 * rather than copying the number.
 */
#define MF_ULTRALIGHT_POLLER_STANDARD_FWT_FC (60000)

/**
 * @brief MfUltralightPoller opaque type definition.
 */
typedef struct MfUltralightPoller MfUltralightPoller;

/**
 * @brief Enumeration of possible MfUltralight poller event types.
 */
typedef enum {
    MfUltralightPollerEventTypeRequestMode, /**< Poller requests for operating mode. */
    MfUltralightPollerEventTypeAuthRequest, /**< Poller requests to fill authentication context. */
    MfUltralightPollerEventTypeAuthSuccess, /**< Authentication succeeded. */
    MfUltralightPollerEventTypeAuthFailed, /**< Authentication failed. */
    MfUltralightPollerEventTypeReadSuccess, /**< Poller read card successfully. */
    MfUltralightPollerEventTypeReadFailed, /**< Poller failed to read card. */
    MfUltralightPollerEventTypeRequestWriteData, /**< Poller request card data for write operation. */
    MfUltralightPollerEventTypeCardMismatch, /**< Type of card for writing differs from presented one. */
    MfUltralightPollerEventTypeCardLocked, /**< Presented card is locked by password, AUTH0 or lock bytes. */
    MfUltralightPollerEventTypeWriteSuccess, /**< Poller wrote card successfully. */
    MfUltralightPollerEventTypeWriteFail, /**< Poller failed to write card. */
    MfUltralightPollerEventTypeRequestKey, /**< Poller requests key for dict attack. */
    MfUltralightPollerEventTypeWriteKeyRequest, /**< Poller asks user whether to overwrite 3DES key on target. */
} MfUltralightPollerEventType;

/**
 * @brief Enumeration of possible MfUltralight poller operating modes.
 */
typedef enum {
    MfUltralightPollerModeRead, /**< Poller will only read card. It's a default mode. */
    MfUltralightPollerModeWrite, /**< Poller will write already saved card to another presented card. */
    MfUltralightPollerModeDictAttack, /**< Poller will perform dictionary attack against card. */
} MfUltralightPollerMode;

/**
 * @brief MfUltralight poller authentication context.
 */
typedef struct {
    MfUltralightAuthPassword password; /**< Password to be used for authentication. */
    MfUltralightC3DesAuthKey tdes_key; /**< 3DES key to be used for authentication (UL-C). */
    MfUltralightAesKey aes_key; /**< AES key to be used for authentication (UL-AES). */
    MfUltralightAesKeyType aes_key_type; /**< Which UL-AES key slot to authenticate against. */
    MfUltralightAuthPack pack; /**< Pack received on successful authentication. */
    bool auth_success; /**< Set to true if authentication succeeded, false otherwise. */
    bool skip_auth; /**< Set to true if authentication should be skipped, false otherwise. */
} MfUltralightPollerAuthContext;

/**
 * @brief MfUltralight poller key request data.
 */
typedef struct {
    MfUltralightC3DesAuthKey key; /**< 3DES key to try (UL-C). */
    MfUltralightAesKey aes_key; /**< AES key to try (UL-AES). */
    bool key_provided; /**< Set to true if key was provided, false to stop attack. */
} MfUltralightPollerKeyRequestData;

/**
 * @brief MfUltralight poller event data.
 */
typedef union {
    MfUltralightPollerAuthContext auth_context; /**< Authentication context. */
    MfUltralightError error; /**< Error code indicating reading fail reason. */
    const MfUltralightData* write_data; /**< Data to be written to card. */
    MfUltralightPollerMode poller_mode; /**< Mode to operate in. */
    MfUltralightPollerKeyRequestData key_request_data; /**< Key request data. */
    bool write_key_skip; /**< Set to true by callback to skip writing 3DES key pages. */
} MfUltralightPollerEventData;

/**
 * @brief MfUltralight poller event structure.
 *
 * Upon emission of an event, an instance of this struct will be passed to the callback.
 */
typedef struct {
    MfUltralightPollerEventType type; /**< Type of emitted event. */
    MfUltralightPollerEventData* data; /**< Pointer to event specific data. */
} MfUltralightPollerEvent;

/**
 * @brief Perform authentication with password.
 *
 * Must ONLY be used inside the callback function.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in, out] data pointer to the authentication context.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_auth_pwd(
    MfUltralightPoller* instance,
    MfUltralightPollerAuthContext* data);

/**
 * @brief Start authentication procedure.
 *
 * Must ONLY be used inside the callback function.
 *
 * This function is used to start authentication process for Ultralight C cards.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] RndA Randomly generated block which is required for authentication process.
 * @param[out] output Authentication encryption result.
 * @return MfUltralightErrorNone if card supports authentication command, an error code on otherwise.
 */
MfUltralightError mf_ultralight_poller_authenticate_start(
    MfUltralightPoller* instance,
    const uint8_t* RndA,
    uint8_t* output);

/**
 * @brief End authentication procedure
 * 
 * This function is used to end authentication process for Ultralight C cards.
 * 
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] RndB Block received from the card (card generates it randomly) which is required for authentication process.
 * @param[in] request Contains data of RndA + RndB', where RndB' is decoded and shifted RndB received from the card on previous step.
 * @param[out] response Must return RndA' which an encrypted shifted RndA value received from the card and decrypted by this function.
*/
MfUltralightError mf_ultralight_poller_authenticate_end(
    MfUltralightPoller* instance,
    const uint8_t* RndB,
    const uint8_t* request,
    uint8_t* response);

/**
 * @brief Read one UL-C authentication nonce without knowing the key.
 *
 * Must ONLY be used inside the callback function.
 *
 * Sends AUTHENTICATE part 1 (0x1A 0x00) and hands back the card's encrypted nonce ek(RndB)
 * verbatim, leaving the authentication deliberately unfinished. Unlike
 * mf_ultralight_poller_authenticate_start(), no key is involved, so this works against a card
 * whose key is unknown. mf_ultralight_poller_authentication_test() is the same exchange with the
 * nonce discarded.
 *
 * Sampling a card's nonce generator with this requires dropping the field between draws
 * (NfcCommandReset); see applications/main/nfc/helpers/mf_ultralight_key_recovery.h.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[out] enc_rnd_b buffer of MF_ULTRALIGHT_C_AUTH_RND_BLOCK_SIZE bytes for ek(RndB). Zeroed
 *             on failure, so a caller cannot mistake a stale buffer for a nonce the card sent.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError
    mf_ultralight_poller_c_read_auth_nonce(MfUltralightPoller* instance, uint8_t* enc_rnd_b);

/**
 * @brief Run the whole Ultralight-C authentication with a known key.
 *
 * Must ONLY be used inside the callback function.
 *
 * The three-pass 2TDEA handshake in one call: generates RndA, exchanges it, and checks the
 * card's answer. Use it to prove a key rather than driving
 * mf_ultralight_poller_authenticate_start()/_end() by hand, which needs the poller's private
 * crypto context.
 *
 * On return the key is also the poller's current authentication key, whatever the outcome.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] key the 16-byte 2TDEA key in authentication order - the order
 *            mf_ultralight_3des_get_key() returns and the Ultralight-C dictionary stores, which
 *            is NOT the order the card's own pages 0x2C..0x2F hold it in.
 * @return MfUltralightErrorNone if the card proved the key; MfUltralightErrorAuth if the card
 *         completed the handshake and the key is wrong; MfUltralightErrorProtocol if the card
 *         refused or garbled the exchange, which says nothing about the key; or
 *         MfUltralightErrorNotPresent / MfUltralightErrorTimeout if it stopped answering.
 */
MfUltralightError mf_ultralight_poller_c_authenticate(
    MfUltralightPoller* instance,
    const MfUltralightC3DesAuthKey* key);

/**
 * @brief Exchange a raw frame with the card, appending and validating nothing.
 *
 * Must ONLY be used inside the callback function.
 *
 * The counterpart of mf_ultralight_poller_read_page() and friends for callers that need the
 * frame exactly as sent and the response exactly as received: no CRC is appended to @p tx_buffer
 * and none is checked or trimmed from @p rx_buffer, so a response carrying a deliberately broken
 * CRC survives instead of being reported as an error. Mirrors mf_classic_poller_send_frame().
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] tx_buffer frame to send, including a CRC if the card expects one.
 * @param[out] rx_buffer response, CRC bytes included. A card that rejects the frame answers with
 *             a 4-bit NAK, which arrives as one byte with a bit count of 4. A response longer
 *             than this buffer's capacity is reported rather than truncated.
 * @param[in] fwt_fc frame waiting time, in carrier cycles.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_send_frame(
    MfUltralightPoller* instance,
    const BitBuffer* tx_buffer,
    BitBuffer* rx_buffer,
    uint32_t fwt_fc);

/**
 * @brief Read page from card.
 *
 * Must ONLY be used inside the callback function.
 *
 * Send read command and parse response. The response on this command is data of 4 pages starting
 * from the page specified in the command.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] start_page page number to be read.
 * @param[out] data pointer to the MfUltralightPageReadCommandData structure to be filled with page data.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_read_page(
    MfUltralightPoller* instance,
    uint8_t start_page,
    MfUltralightPageReadCommandData* data);

/**
 * @brief Read page from sector.
 *
 * Must ONLY be used inside the callback function.
 *
 * This command should be used for NTAGI2C tags.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] sector sector number to be read.
 * @param[in] tag tag number to be read.
 * @param[out] data pointer to the MfUltralightPageReadCommandData structure to be filled with page data.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_read_page_from_sector(
    MfUltralightPoller* instance,
    uint8_t sector,
    uint8_t tag,
    MfUltralightPageReadCommandData* data);

/**
 * @brief Write page to card.
 *
 * Must ONLY be used inside the callback function.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] page page number to be written.
 * @param[in] data pointer to the MfUltralightPage structure to be written.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_write_page(
    MfUltralightPoller* instance,
    uint8_t page,
    const MfUltralightPage* data);

/**
 * @brief Read version from card.
 *
 * Must ONLY be used inside the callback function.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[out] data pointer to the MfUltralightVersion structure to be filled.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError
    mf_ultralight_poller_read_version(MfUltralightPoller* instance, MfUltralightVersion* data);

/**
 * @brief Read signature from card.
 *
 * Must ONLY be used inside the callback function.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[out] data pointer to the MfUltralightSignature structure to be filled.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError
    mf_ultralight_poller_read_signature(MfUltralightPoller* instance, MfUltralightSignature* data);

/**
 * @brief Read counter from card.
 *
 * Must ONLY be used inside the callback function.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] counter_num counter number to be read.
 * @param[out] data pointer to the MfUltralightCounter structure to be filled.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_read_counter(
    MfUltralightPoller* instance,
    uint8_t counter_num,
    MfUltralightCounter* data);

/**
 * @brief Read tearing flag from card.
 *
 * Must ONLY be used inside the callback function.
 *
 * @param[in, out] instance pointer to the instance to be used in the transaction.
 * @param[in] tearing_falg_num tearing flag number to be read.
 * @param[out] data pointer to the MfUltralightTearingFlag structure to be filled.
 * @return MfUltralightErrorNone on success, an error code on failure.
 */
MfUltralightError mf_ultralight_poller_read_tearing_flag(
    MfUltralightPoller* instance,
    uint8_t tearing_falg_num,
    MfUltralightTearingFlag* data);

#ifdef __cplusplus
}
#endif
