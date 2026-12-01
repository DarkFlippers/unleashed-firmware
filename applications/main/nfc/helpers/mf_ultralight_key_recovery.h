/**
 * @file mf_ultralight_key_recovery.h
 * @brief Counterfeit MIFARE Ultralight-C 3DES key recovery: card classification and the
 *        challenge file the companion app cracks.
 *
 * Several Ultralight-C clones (Giantec GT23SC4489/ULCG, Feiju FJ8010, USCUID-UL) generate the
 * authentication nonce ek(RndB) from an LFSR instead of a hardware RNG. Zeroing the key four
 * bytes at a time and sampling the nonce in between yields five ciphertexts whose plaintexts are
 * all known-good LFSR states, which reduces recovery of the 112-bit 2TDEA key to four
 * independent 2^28 brute forces - small enough for a phone, far too large for this firmware.
 *
 * So the firmware only collects; the companion app cracks. See
 * `hf mfu desbrute` in the Proxmark3 client for the reference brute force, and
 * "BREAKMEIFYOUCAN!: Exploiting Keyspace Reduction and Relay Attacks in 3DES and AES-protected
 * NFC Technologies" for the attack itself.
 *
 * @warning Collecting the challenges ERASES the card's key - that is what makes the plaintexts
 * known. The key is only recoverable afterwards from the challenge file, so the file is written
 * incrementally (see MfUltralightCRecoveryData::wiped_pages) and an unfinished recovery for a
 * different card is never silently overwritten.
 *
 * This attack does NOT work against genuine NXP cards.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <storage/storage.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MF_ULTRALIGHT_C_RECOVERY_PATH EXT_PATH("nfc/.ulc_challenges")

/** Nonce size, i.e. one ek(RndB) block. */
#define MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE (8)

/**
 * @brief Number of (nonce, key state) samples the brute force needs.
 *
 * One with the key intact, then one after each of the four key pages is zeroed.
 */
#define MF_ULTRALIGHT_C_RECOVERY_STEPS (5)

/** Key pages, zeroed from the last to the first. Page 44 is zeroed last. */
#define MF_ULTRALIGHT_C_RECOVERY_KEY_PAGE_FIRST (44)
#define MF_ULTRALIGHT_C_RECOVERY_KEY_PAGE_LAST  (47)

/**
 * @brief Nonce draws used to classify the card's generator, and the number that must come back
 *        clean before it is called genuine.
 *
 * Both match mfulc_prng_test() in the Proxmark3 client, so the two tools agree on the same card.
 */
#define MF_ULTRALIGHT_C_RECOVERY_PRNG_SAMPLES (40)
#define MF_ULTRALIGHT_C_RECOVERY_PRNG_CLEAR   (39)

/** AUTH0 at or above this leaves the key pages writable without authenticating. */
#define MF_ULTRALIGHT_C_RECOVERY_AUTH0_OPEN (48)

/** @brief Which silicon the card looks like. */
typedef enum {
    MfUltralightCRecoveryChipUnknown,
    MfUltralightCRecoveryChipFeijuFj8010,
    MfUltralightCRecoveryChipUscuidUlVariant1,
    MfUltralightCRecoveryChipUscuidUlVariant2,
    MfUltralightCRecoveryChipUscuidUlUnknownVariant,
    MfUltralightCRecoveryChipGiantec,
} MfUltralightCRecoveryChip;

/** @brief Verdict on the card's nonce generator. Mirrors the Proxmark3 client's mfulc_prng_t. */
typedef enum {
    MfUltralightCRecoveryPrngNotAvailable, /**< Fewer than 2 nonces came back. */
    MfUltralightCRecoveryPrngWeak, /**< A nonce repeated: LFSR, exploitable. */
    MfUltralightCRecoveryPrngInconclusive, /**< No repeat, but too few samples to clear it. */
    MfUltralightCRecoveryPrngGenuine, /**< No repeat across a full sample: hardware RNG. */
} MfUltralightCRecoveryPrng;

/** @brief Whether this card may be attacked, and if not, why not. */
typedef enum {
    MfUltralightCRecoveryGateOk, /**< Safe to proceed. */
    MfUltralightCRecoveryGateReadFailed, /**< Card did not answer the config read. */
    MfUltralightCRecoveryGateKeyLocked, /**< OTP lock bit set: key pages are read-only. */
    MfUltralightCRecoveryGateAuth0Protected, /**< AUTH0 covers the key pages; needs a relay unlock first. */
    MfUltralightCRecoveryGatePrngGenuine, /**< Hardware RNG: the attack does not apply. */
    MfUltralightCRecoveryGatePrngInconclusive, /**< Could not prove the RNG is weak; refuse to erase. */
} MfUltralightCRecoveryGate;

/** @brief Everything collected for one card, and how far the erase got. */
typedef struct {
    uint8_t uid[ISO14443_3A_MAX_UID_SIZE];
    size_t uid_len;
    MfUltralightCRecoveryChip chip;
    MfUltralightCRecoveryPrng prng;
    /**
     * @brief Key pages zeroed so far, 0 to MF_ULTRALIGHT_C_RECOVERY_STEPS - 1.
     *
     * Doubles as the resume point and as the count of valid nonces: after n pages are zeroed,
     * nonces[0..n] are recorded. The card's key is intact only while this is 0.
     */
    uint8_t wiped_pages;
    uint8_t nonces[MF_ULTRALIGHT_C_RECOVERY_STEPS][MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE];
} MfUltralightCRecoveryData;

/** @brief Outcome of looking for an existing challenge file. */
typedef enum {
    MfUltralightCRecoveryLoadNone, /**< No file, or it was unreadable: start fresh. */
    MfUltralightCRecoveryLoadSameCard, /**< File belongs to the presented card: resume from it. */
    MfUltralightCRecoveryLoadOtherCard, /**< Unfinished recovery for a DIFFERENT card - see below. */
} MfUltralightCRecoveryLoad;

/**
 * @brief Human-readable name for a chip guess, for the UI.
 */
const char* mf_ultralight_c_recovery_chip_name(MfUltralightCRecoveryChip chip);

/**
 * @brief Identify a clone from its answer to a bare 0x1A probe sent without a CRC.
 *
 * A USCUID-UL answers that malformed frame with a well-formed 9-byte authentication response
 * carrying a deliberately wrong CRC; XOR-ing the received CRC with the correct one yields a
 * per-variant constant. Anything else (a NAK, a short frame, a valid CRC) is not a USCUID-UL.
 *
 * @param[in] rx response bytes, CRC included, exactly as the card sent them.
 * @param[in] rx_len length of @p rx.
 * @param[out] chip set only when true is returned.
 * @return true if @p rx identifies a USCUID-UL.
 */
bool mf_ultralight_c_recovery_classify_uscuid(
    const uint8_t* rx,
    size_t rx_len,
    MfUltralightCRecoveryChip* chip);

/**
 * @brief Classify a card's nonce generator from a set of draws.
 *
 * Each nonce must come from a separate field session, otherwise the generator is never reset and
 * a weak card looks random.
 *
 * @param[in] nonces @p count nonces, packed MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE bytes each.
 * @param[in] count how many were actually collected (failed draws are simply absent).
 * @param[out] first_dup 1-based index of the first repeated draw, 0 if none; may be NULL.
 * @return the verdict.
 */
MfUltralightCRecoveryPrng
    mf_ultralight_c_recovery_prng_verdict(const uint8_t* nonces, size_t count, size_t* first_dup);

/**
 * @brief Decide whether the card may be erased, from its config pages and generator verdict.
 *
 * @param[in] config_pages 16 bytes: pages 0x28..0x2B as a single READ returns them.
 * @param[in] config_len length of @p config_pages; anything short fails the gate.
 * @param[in] prng verdict from mf_ultralight_c_recovery_prng_verdict().
 * @return MfUltralightCRecoveryGateOk, or the reason to stop.
 */
MfUltralightCRecoveryGate mf_ultralight_c_recovery_gate(
    const uint8_t* config_pages,
    size_t config_len,
    MfUltralightCRecoveryPrng prng);

/**
 * @brief Message for a gate refusal, for the UI. NULL for MfUltralightCRecoveryGateOk.
 */
const char* mf_ultralight_c_recovery_gate_message(MfUltralightCRecoveryGate gate);

/**
 * @brief Load the challenge file and say whether it belongs to the presented card.
 *
 * MfUltralightCRecoveryLoadOtherCard means a previous run erased a different card's key and
 * never finished recovering it. Overwriting the file destroys the only copy of that card's
 * challenges, so the caller must get the user to confirm rather than proceeding.
 *
 * @param[out] data filled in on MfUltralightCRecoveryLoadSameCard, and with the stored UID on
 *             MfUltralightCRecoveryLoadOtherCard so the caller can name it.
 * @param[in] uid UID of the presented card.
 * @param[in] uid_len length of @p uid.
 */
MfUltralightCRecoveryLoad mf_ultralight_c_recovery_load(
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len);

/**
 * @brief Write the challenge file, replacing whatever was there.
 *
 * Called after every single step, because the step that follows erases four more key bytes and
 * a card whose nonces are not on disk cannot be recovered at all.
 *
 * @return true if the file is on disk.
 */
bool mf_ultralight_c_recovery_save(const MfUltralightCRecoveryData* data);

/**
 * @brief Delete the challenge file.
 *
 * Only for once the key is recovered and restored: until then the file is the card's only way
 * back.
 */
bool mf_ultralight_c_recovery_delete(void);

#ifdef __cplusplus
}
#endif
