/**
 * @file mf_ultralight_key_recovery.h
 * @brief Counterfeit MIFARE Ultralight-C 3DES key recovery: card classification and the
 *        challenge file the companion app cracks.
 *
 * Several Ultralight-C clones (Giantec GT23SC4489/ULCG, Feiju FJ8010, USCUID-UL) generate the
 * authentication nonce ek(RndB) from an LFSR instead of a hardware RNG. Zeroing the key four
 * bytes at a time and sampling the nonce in between leaves only one unknown 4-byte segment per
 * step, and a candidate for that segment is recognised by its plaintext being a reachable LFSR
 * state. Recovery of the 112-bit 2TDEA key therefore costs four successive 2^28 searches, each
 * seeded with the segments already recovered, rather than 2^112 - small enough for a phone, far
 * too large for this firmware.
 *
 * So the firmware only collects; the companion app cracks. See `hf mfu desbrute` in the
 * Proxmark3 client for the reference brute force, and "BREAKMEIFYOUCAN!: Exploiting Keyspace
 * Reduction and Relay Attacks in 3DES and AES-protected NFC Technologies" for the attack itself.
 *
 * @warning Collecting the challenges ERASES the card's key - that is what reduces each step to a
 * single unknown segment. Afterwards the key is in no file and on no card: the challenge file
 * holds the nonces it has to be computed from, which is why the file is committed after every
 * step (see mf_ultralight_c_recovery_save()) and is named after the card's UID, so two
 * interrupted recoveries cannot overwrite each other.
 *
 * This attack does NOT work against genuine NXP cards, and the gate below refuses to erase a card
 * it cannot prove is a clone.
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

/**
 * @brief Directory holding one challenge file per card, named "<UID>.nfc".
 *
 * One file per card rather than a single fixed path, following mf_classic_key_cache: the file is
 * the only copy of an erased card's key material, so a second card must not be able to land on
 * the same name. Dot-prefixed, so it stays out of the user's browser.
 */
#define MF_ULTRALIGHT_C_RECOVERY_FOLDER EXT_PATH("nfc/.ulc_recovery")

/** Nonce size, i.e. one ek(RndB) block. */
#define MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE MF_ULTRALIGHT_C_AUTH_RND_BLOCK_SIZE

/**
 * @brief Bytes of configuration the gate needs: pages 0x28..0x2B, as one READ returns them.
 *
 * Shared with the caller that does the reading, because the gate rejects anything shorter.
 */
#define MF_ULTRALIGHT_C_RECOVERY_CONFIG_SIZE (4 * MF_ULTRALIGHT_PAGE_SIZE)

/**
 * @brief Number of (nonce, key state) samples the brute force needs.
 *
 * One with the key intact, then one after each of the four key pages is zeroed.
 */
#define MF_ULTRALIGHT_C_RECOVERY_STEPS (5)

/**
 * @brief Nonce draws used to classify the card's generator, and the number that must come back
 *        clean before it is called genuine.
 *
 * Same values as mfulc_prng_test() in the Proxmark3 client, so the two tools agree on the same
 * card. The draw loop itself belongs to the caller; only the verdict lives here.
 */
#define MF_ULTRALIGHT_C_RECOVERY_PRNG_SAMPLES (40)
#define MF_ULTRALIGHT_C_RECOVERY_PRNG_CLEAR   (39)

/**
 * @brief Buffer size for the fingerprint probe exchange.
 *
 * Generous for frames whose longest legitimate answer is 11 bytes, because these probes exist to
 * provoke undocumented replies out of counterfeit silicon. A reply that still does not fit is
 * reported as an error and discarded whole - nothing partial is ever inspected - so this decides
 * whether an unexpected answer can be looked at at all.
 */
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_BUFFER_SIZE (64)

/**
 * @brief AUTH0 at or above this leaves the key pages writable without authenticating.
 *
 * Deliberately stricter than the Proxmark3 client's 0x2F: that value leaves only pages
 * 0x2C..0x2E writable, and this attack has to write all four key pages, 0x2C..0x2F.
 */
#define MF_ULTRALIGHT_C_RECOVERY_AUTH0_OPEN (48)

/**
 * @brief Which silicon the card looks like.
 *
 * @warning The ordinals are persisted in the challenge file and read by the companion app, so
 * enumerators may only be appended, never inserted or reordered.
 */
typedef enum {
    MfUltralightCRecoveryChipUnknown = 0, /**< Also the value a zero-filled struct carries. */
    MfUltralightCRecoveryChipFeijuFj8010 = 1,
    MfUltralightCRecoveryChipUscuidUlVariant1 = 2,
    MfUltralightCRecoveryChipUscuidUlVariant2 = 3,
    MfUltralightCRecoveryChipUscuidUlUnknownVariant = 4,
    MfUltralightCRecoveryChipGiantec = 5,

    MfUltralightCRecoveryChipNum, /**< Bound for validating a value read from a file. */
} MfUltralightCRecoveryChip;

/**
 * @brief Verdict on the card's nonce generator.
 *
 * The same four verdicts as the Proxmark3 client's mfulc_prng_t, though not the same ordinals -
 * these are not a shared wire format.
 */
typedef enum {
    MfUltralightCRecoveryPrngNotAvailable = 0, /**< Fewer than 2 usable nonces came back. */
    MfUltralightCRecoveryPrngWeak, /**< A nonce repeated: LFSR, exploitable. */
    MfUltralightCRecoveryPrngInconclusive, /**< No repeat, but too few draws to clear it. */
    MfUltralightCRecoveryPrngGenuine, /**< No repeat across at least ..._PRNG_CLEAR draws. */
} MfUltralightCRecoveryPrng;

/**
 * @brief Whether this card may be erased, and if not, why not.
 *
 * Zero is a refusal, not permission: this enum authorises an irreversible operation, so a value
 * nobody assigned must not read as "go ahead". Test it with mf_ultralight_c_recovery_gate_is_ok()
 * rather than against zero.
 */
typedef enum {
    MfUltralightCRecoveryGateUnknown = 0, /**< Never decided. Refuses. */
    MfUltralightCRecoveryGateOk, /**< Safe to proceed. */
    MfUltralightCRecoveryGateReadFailed, /**< Config pages did not come back. */
    MfUltralightCRecoveryGateKeyLocked, /**< OTP lock bit set: key pages are read-only. */
    MfUltralightCRecoveryGateAuth0Protected, /**< AUTH0 covers the key pages; needs an unlock. */
    MfUltralightCRecoveryGatePrngGenuine, /**< Hardware RNG: the attack does not apply. */
    MfUltralightCRecoveryGatePrngInconclusive, /**< Weak RNG unproven; refuse to erase. */
} MfUltralightCRecoveryGate;

/**
 * @brief Everything collected for one card, and how far the erase got.
 *
 * Maintained through mf_ultralight_c_recovery_data_init() and
 * mf_ultralight_c_recovery_data_add_nonce(); building one by hand risks a state that looks
 * complete on disk but holds a nonce that was never sampled, which is unrecoverable rather than
 * merely wrong.
 *
 * The generator verdict is deliberately absent: it describes the card, not the collection, and
 * re-testing each session is cheap next to erasing a key on a stale classification.
 */
typedef struct {
    uint8_t uid[ISO14443_3A_MAX_UID_SIZE];
    size_t uid_len;
    MfUltralightCRecoveryChip chip;
    /**
     * @brief Key pages zeroed so far, 0 to MF_ULTRALIGHT_C_RECOVERY_STEPS - 1.
     *
     * Doubles as the resume point and as the index of the newest nonce: after n pages are
     * zeroed, nonces[0] through nonces[n] are all populated, so there are n + 1 of them. The
     * card's key is intact only while this is 0.
     */
    uint8_t wiped_pages;
    uint8_t nonces[MF_ULTRALIGHT_C_RECOVERY_STEPS][MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE];
} MfUltralightCRecoveryData;

/** @brief Outcome of looking for a card's challenge file. */
typedef enum {
    MfUltralightCRecoveryLoadNone = 0, /**< No file for this card: nothing has been erased yet. */
    MfUltralightCRecoveryLoadResumable, /**< File read; the card is erased this far. Resume it. */
    /**
     * @brief A file for this card exists but could not be read.
     *
     * The card is erased by an unknown amount and the record of it is damaged, so there is no
     * safe way forward: the caller must refuse to erase anything further and must not overwrite
     * the file, because a fresh run would record nonces under labels that do not match the
     * card's actual key state.
     */
    MfUltralightCRecoveryLoadDamaged,
} MfUltralightCRecoveryLoad;

/** @brief Human-readable name for a chip guess, for the UI. Never NULL. */
const char* mf_ultralight_c_recovery_chip_name(MfUltralightCRecoveryChip chip);

/**
 * @brief Identify a clone from its answer to a bare 0x1A probe sent without a CRC.
 *
 * A USCUID-UL answers that malformed frame with a well-formed 9-byte authentication response
 * carrying a deliberately wrong CRC. The wrong CRC itself is not constant - it is computed over a
 * nonce that changes every draw - but XOR-ed against the correct CRC over the same 9 bytes it
 * yields a per-variant constant. Anything else (a NAK, a short frame, a correct CRC) is not a
 * USCUID-UL.
 *
 * @param[in] rx response bytes, CRC included, exactly as the card sent them.
 * @param[in] rx_len length of @p rx.
 * @param[out] chip written only when true is returned.
 * @return true if @p rx identifies a USCUID-UL.
 */
bool mf_ultralight_c_recovery_classify_uscuid(
    const uint8_t* rx,
    size_t rx_len,
    MfUltralightCRecoveryChip* chip);

/**
 * @brief Identify a Feiju FJ8010 from its answer to a CRC-correct 0x1A 0x2F probe.
 *
 * A well-formed authentication response to a frame that names a key page is not something a
 * genuine card does. Beside the USCUID test so that every verdict this module can reach is
 * written in one place.
 *
 * @param[in] rx response bytes, CRC included, exactly as the card sent them.
 * @param[in] rx_len length of @p rx.
 * @param[out] chip written only when true is returned.
 * @return true if @p rx identifies a Feiju FJ8010.
 */
bool mf_ultralight_c_recovery_classify_feiju(
    const uint8_t* rx,
    size_t rx_len,
    MfUltralightCRecoveryChip* chip);

/**
 * @brief Classify a card's nonce generator from a set of draws.
 *
 * Each nonce must come from a separate field session, otherwise the generator is never reset and
 * a weak card looks random. Draws that failed must be left out of @p count rather than passed as
 * empty slots: an all-zero nonce is treated as a collection bug and makes the whole set
 * inconclusive, because counting it as a repeat would authorise erasing a card that was never
 * actually sampled.
 *
 * @param[in] nonces @p count nonces, packed MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE bytes each.
 * @param[in] count how many were collected.
 * @param[out] first_dup 1-based index of the first repeated draw, 0 if none; may be NULL.
 * @return the verdict.
 */
MfUltralightCRecoveryPrng
    mf_ultralight_c_recovery_prng_verdict(const uint8_t* nonces, size_t count, size_t* first_dup);

/**
 * @brief Is an empty nonce? A card that answers with one has not given a usable draw.
 *
 * Exported because the scene needs the same rule the file writer enforces: a zero nonce trips a
 * furi_check inside mf_ultralight_c_recovery_data_add_nonce(), so a second implementation
 * diverging from this one is a crash rather than a wrong answer.
 */
bool mf_ultralight_c_recovery_nonce_is_zero(const uint8_t* nonce);

/**
 * @brief Decide whether the card's configuration allows the attack at all.
 *
 * The half of the gate that needs no generator verdict, so a caller can refuse an OTP-locked or
 * AUTH0-protected card before spending the draws. Exists as its own predicate because the
 * alternative - calling the full gate with an invented verdict - makes an irreversible decision
 * rest on a placeholder argument that nothing checks.
 *
 * @param[in] config_pages 16 bytes: pages 0x28..0x2B as a single READ returns them.
 * @param[in] config_len length of @p config_pages.
 * @return MfUltralightCRecoveryGateOk, or the configuration's reason to stop.
 */
MfUltralightCRecoveryGate
    mf_ultralight_c_recovery_gate_config(const uint8_t* config_pages, size_t config_len);

/**
 * @brief Decide whether the card's generator allows erasing its key.
 *
 * The other half of the gate, for a caller that has already cleared
 * mf_ultralight_c_recovery_gate_config(). A card part way through an erase does not come back
 * here: finishing the collection is its only way back, so the caller resumes it without
 * re-earning this verdict.
 *
 * @param[in] prng verdict from mf_ultralight_c_recovery_prng_verdict().
 * @return MfUltralightCRecoveryGateOk, or the reason to stop.
 */
MfUltralightCRecoveryGate mf_ultralight_c_recovery_gate_prng(MfUltralightCRecoveryPrng prng);

/** @brief True only for the one gate value that permits erasing the key. */
bool mf_ultralight_c_recovery_gate_is_ok(MfUltralightCRecoveryGate gate);

/** @brief Message for a gate refusal, for the UI. NULL only for the "proceed" verdict. */
const char* mf_ultralight_c_recovery_gate_message(MfUltralightCRecoveryGate gate);

/**
 * @brief Start a collection: the card is still intact and its first nonce is in hand.
 *
 * @param[out] data zero-filled and populated.
 * @param[in] uid card UID, 4, 7 or 10 bytes (an Ultralight-C is always 7).
 * @param[in] uid_len length of @p uid.
 * @param[in] chip classification, for the UI and the file.
 * @param[in] first_nonce ek(RndB) sampled with the key still intact. Must not be all zero.
 */
void mf_ultralight_c_recovery_data_init(
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len,
    MfUltralightCRecoveryChip chip,
    const uint8_t* first_nonce);

/**
 * @brief Record the nonce sampled after the next key page was zeroed.
 *
 * Raises wiped_pages and stores the nonce in one step, so the file can never claim a nonce that
 * was not sampled. Call it only once the page write succeeded and the nonce came back.
 *
 * @param[in, out] data collection to extend; must not already be complete.
 * @param[in] nonce ek(RndB) sampled at the new key state. Must not be all zero.
 */
void mf_ultralight_c_recovery_data_add_nonce(MfUltralightCRecoveryData* data, const uint8_t* nonce);

/** @brief True once all four key pages are zeroed and all five nonces are collected. */
bool mf_ultralight_c_recovery_is_complete(const MfUltralightCRecoveryData* data);

/**
 * @brief The key page to zero next.
 *
 * The key pages are erased from MF_ULTRALIGHT_C_KEY_PAGE_LAST downwards, and this is the only
 * place that direction is encoded: zeroing them in the other order silently produces nonces
 * whose labels do not match the key states they were sampled at. Must not be called on a
 * complete collection.
 */
uint8_t mf_ultralight_c_recovery_next_key_page(const MfUltralightCRecoveryData* data);

/**
 * @brief Look for this card's challenge file.
 *
 * @param[out] data populated only on MfUltralightCRecoveryLoadResumable; untouched otherwise.
 * @param[in] uid UID of the presented card.
 * @param[in] uid_len length of @p uid.
 */
MfUltralightCRecoveryLoad mf_ultralight_c_recovery_load(
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len);

/**
 * @brief Create both folders this feature writes into, if they are not already there.
 *
 * Called when a recovery starts, which is the last moment before either folder is needed. The
 * challenge folder is written by this firmware; the restore folder is written by the app over
 * RPC, and the RPC storage handler cannot create a missing parent - so without this an SD card
 * that has never run the feature takes the app's key hand-back and silently drops it, after the
 * card's key pages are already erased.
 */
void mf_ultralight_c_recovery_prepare_folders(void);

/**
 * @brief Commit the collection to the card's challenge file.
 *
 * Called after every step, because the step that follows erases four more key bytes and a card
 * whose nonces are not on disk cannot be recovered at all. The write goes to a temporary file
 * which replaces the live one only once it is closed intact, so a failure part way through
 * leaves the previous file - and therefore the earlier nonces - untouched.
 *
 * @return true if the collection is on disk. On false nothing was replaced, and the previously
 *         saved state is still there.
 */
bool mf_ultralight_c_recovery_save(const MfUltralightCRecoveryData* data);

/**
 * @brief Delete a card's challenge file.
 *
 * Only for once the key is recovered and restored: until then the file is the card's only way
 * back.
 */
bool mf_ultralight_c_recovery_delete(const uint8_t* uid, size_t uid_len);

/**
 * @brief Folder holding one restore file per card, named "<UID>.nfc".
 *
 * The companion app's half of the handover: it cracks a challenge file and leaves the key here.
 * Nothing in this firmware writes one, so until that app exists the file is placed by hand.
 *
 * Separate from the challenge folder on purpose: the app only ever creates files here, so it
 * never has to rewrite the one file that is an erased card's only way back.
 *
 * The format is a FlipperFormat file, and the reader accepts exactly this:
 *
 *     Filetype: Flipper Ultralight-C key restore
 *     Version: 1
 *     UID len: 7
 *     UID: 04 15 91 0A 59 96 12
 *     Key: 42 52 45 41 4B 4D 45 49 46 59 4F 55 43 41 4E 21
 *
 * UID must match both the filename and the card. Key is 16 bytes in authentication order, i.e.
 * what the brute force recovers and what the dictionary stores - see
 * mf_ultralight_3des_key_swap_order() for the order the card's own pages use.
 */
#define MF_ULTRALIGHT_C_RESTORE_FOLDER EXT_PATH("nfc/.ulc_restore")

/** @brief Key pages to write, i.e. how many steps the write takes. */
#define MF_ULTRALIGHT_C_RESTORE_KEY_PAGES \
    (MF_ULTRALIGHT_C_KEY_PAGE_LAST - MF_ULTRALIGHT_C_KEY_PAGE_FIRST + 1)

/** @brief Outcome of looking for a card's restore file. */
typedef enum {
    MfUltralightCRestoreLoadNone = 0, /**< No file: the app has not delivered a key yet. */
    MfUltralightCRestoreLoadOk, /**< Key read and its UID matches the card. */
    /**
     * @brief A file for this card exists but could not be used, or storage would not say.
     *
     * Unreadable, wrong version, carrying another card's UID, or missing its Key. Also an empty
     * key, which an erased card would accept and prove, destroying the challenges that are the
     * only way to the real one. Nothing is written: a key from a file like this would lock the
     * card with something nobody can reproduce.
     */
    MfUltralightCRestoreLoadDamaged,
} MfUltralightCRestoreLoad;

/**
 * @brief Is there a restore file for this card?
 *
 * For deciding whether to offer the restore at all. It does not validate the contents, so a
 * true here can still be followed by MfUltralightCRestoreLoadDamaged.
 */
bool mf_ultralight_c_restore_exists(const uint8_t* uid, size_t uid_len);

/**
 * @brief Read the key the app recovered for this card.
 *
 * @param[out] key MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE bytes, written only on
 *             MfUltralightCRestoreLoadOk.
 * @param[in] uid UID of the presented card.
 * @param[in] uid_len length of @p uid.
 */
MfUltralightCRestoreLoad
    mf_ultralight_c_restore_load(uint8_t* key, const uint8_t* uid, size_t uid_len);

/**
 * @brief Delete a card's restore file.
 *
 * Only once the key is back on the card and proven by an authentication: the file is where the
 * recovered key lives until then.
 */
bool mf_ultralight_c_restore_delete(const uint8_t* uid, size_t uid_len);

#ifdef __cplusplus
}
#endif
