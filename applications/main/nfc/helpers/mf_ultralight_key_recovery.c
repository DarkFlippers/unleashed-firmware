#include "mf_ultralight_key_recovery.h"

#include <furi.h>
#include <flipper_format/flipper_format.h>
#include <nfc/helpers/iso14443_crc.h>
#include <toolbox/bit_buffer.h>

#define TAG "MfUlCKeyRecovery"

#define MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE    "Flipper Ultralight-C key recovery"
#define MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION (1)

#define MF_ULTRALIGHT_C_RESTORE_FILE_TYPE    "Flipper Ultralight-C key restore"
#define MF_ULTRALIGHT_C_RESTORE_FILE_VERSION (1)

#define MF_ULTRALIGHT_C_RECOVERY_EXTENSION  ".nfc"
/** The live file plus this suffix; see mf_ultralight_c_recovery_save(). */
#define MF_ULTRALIGHT_C_RECOVERY_TMP_SUFFIX ".tmp"

/** A USCUID-UL authentication response, plus the CRC the card appends to it. */
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE MF_ULTRALIGHT_C_AUTH_RESPONSE_SIZE
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE \
    (MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE + ISO14443_CRC_SIZE)

/**
 * Per-variant constants: received CRC XOR correct CRC, low byte first, matching the byte order
 * iso14443_crc_append() emits and the order mfulc_fingerprint() compares in the Proxmark3
 * client, so both tools name the same variant for the same card.
 */
#define MF_ULTRALIGHT_C_RECOVERY_USCUID_V1_SIG_LOW  (0x6C)
#define MF_ULTRALIGHT_C_RECOVERY_USCUID_V1_SIG_HIGH (0xF3)
#define MF_ULTRALIGHT_C_RECOVERY_USCUID_V2_SIG_LOW  (0xB4)
#define MF_ULTRALIGHT_C_RECOVERY_USCUID_V2_SIG_HIGH (0xC5)

/** Keys in the challenge file, named after the percentage of the key still intact. */
static const char* mf_ultralight_c_recovery_nonce_keys[MF_ULTRALIGHT_C_RECOVERY_STEPS] = {
    "Challenge 100",
    "Challenge 75",
    "Challenge 50",
    "Challenge 25",
    "Challenge 0",
};

bool mf_ultralight_c_recovery_classify_feiju(
    const uint8_t* rx,
    size_t rx_len,
    MfUltralightCRecoveryChip* chip) {
    furi_check(rx);
    furi_check(chip);

    // 0xAF is the AUTHENTICATE part 1 answer code; the protocol headers name the AES variant's
    // response sizes but not the code itself.
    if(rx_len != MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE) return false;
    if(rx[0] != 0xAF) return false;

    *chip = MfUltralightCRecoveryChipFeijuFj8010;
    return true;
}

bool mf_ultralight_c_recovery_nonce_is_zero(const uint8_t* nonce) {
    furi_check(nonce);

    static const uint8_t zero[MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE] = {};
    return memcmp(nonce, zero, sizeof(zero)) == 0;
}

static bool mf_ultralight_c_recovery_uid_len_valid(size_t uid_len) {
    return (uid_len == ISO14443_3A_UID_4_BYTES) || (uid_len == ISO14443_3A_UID_7_BYTES) ||
           (uid_len == ISO14443_3A_UID_10_BYTES);
}

/** Builds "<folder>/<uid hex>.nfc". */
static void mf_ultralight_c_recovery_path(
    FuriString* path,
    const char* folder,
    const uint8_t* uid,
    size_t uid_len) {
    furi_string_printf(path, "%s/", folder);
    for(size_t i = 0; i < uid_len; i++) {
        furi_string_cat_printf(path, "%02X", uid[i]);
    }
    furi_string_cat_str(path, MF_ULTRALIGHT_C_RECOVERY_EXTENSION);
}

const char* mf_ultralight_c_recovery_chip_name(MfUltralightCRecoveryChip chip) {
    switch(chip) {
    case MfUltralightCRecoveryChipFeijuFj8010:
        return "Feiju FJ8010";
    case MfUltralightCRecoveryChipUscuidUlVariant1:
        return "USCUID-UL v1";
    case MfUltralightCRecoveryChipUscuidUlVariant2:
        return "USCUID-UL v2";
    case MfUltralightCRecoveryChipUscuidUlUnknownVariant:
        return "USCUID-UL";
    case MfUltralightCRecoveryChipGiantec:
        return "Giantec GT23SC4489";
    case MfUltralightCRecoveryChipUnknown:
    case MfUltralightCRecoveryChipNum:
        break;
    }
    // After the switch rather than in a `default:`, which is how gate_message()
    // and restore_gate_message() do it and for the same reason: a `default:`
    // would silence -Wswitch, so a chip appended to the enum would render as
    // "unknown" instead of breaking the build. C still wants a return on the
    // path where the value is outside the enum, and this is it.
    return "unknown";
}

bool mf_ultralight_c_recovery_classify_uscuid(
    const uint8_t* rx,
    size_t rx_len,
    MfUltralightCRecoveryChip* chip) {
    furi_check(rx);
    furi_check(chip);

    // A card that rejects the malformed probe answers with a 4-bit NAK, which arrives as one
    // byte, not as a frame of this length.
    if(rx_len != MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE) return false;
    if(rx[0] != 0xAF) return false;

    // Reuse the stack's own CRC rather than a second implementation here. Its public surface is
    // BitBuffer-only, hence the allocation.
    BitBuffer* buf = bit_buffer_alloc(MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE);
    bit_buffer_copy_bytes(buf, rx, MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE);
    iso14443_crc_append(Iso14443CrcTypeA, buf);
    const uint8_t* correct = bit_buffer_get_data(buf) + MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE;

    const uint8_t sig_low = correct[0] ^ rx[MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE];
    const uint8_t sig_high = correct[1] ^ rx[MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE + 1];
    bit_buffer_free(buf);

    // A correct CRC means a card that simply accepted the frame, not the quirk we are after.
    // The Proxmark3 client would still call that a USCUID-UL of an unknown variant; refusing it
    // here keeps a genuine card from being classified as a clone.
    if((sig_low == 0) && (sig_high == 0)) return false;

    if((sig_low == MF_ULTRALIGHT_C_RECOVERY_USCUID_V1_SIG_LOW) &&
       (sig_high == MF_ULTRALIGHT_C_RECOVERY_USCUID_V1_SIG_HIGH)) {
        *chip = MfUltralightCRecoveryChipUscuidUlVariant1;
    } else if(
        (sig_low == MF_ULTRALIGHT_C_RECOVERY_USCUID_V2_SIG_LOW) &&
        (sig_high == MF_ULTRALIGHT_C_RECOVERY_USCUID_V2_SIG_HIGH)) {
        *chip = MfUltralightCRecoveryChipUscuidUlVariant2;
    } else {
        FURI_LOG_W(
            TAG, "Unknown USCUID-UL CRC signature %02X%02X, please report", sig_low, sig_high);
        *chip = MfUltralightCRecoveryChipUscuidUlUnknownVariant;
    }
    return true;
}

MfUltralightCRecoveryPrng
    mf_ultralight_c_recovery_prng_verdict(const uint8_t* nonces, size_t count, size_t* first_dup) {
    furi_check(nonces || count == 0);

    if(first_dup) *first_dup = 0;
    if(count < 2) return MfUltralightCRecoveryPrngNotAvailable;

    for(size_t i = 0; i < count; i++) {
        const uint8_t* nonce = nonces + i * MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE;

        // An all-zero draw is a collection bug - a slot that was never written - not a card
        // property. Letting it match another zero slot would report Weak, and Weak is the one
        // verdict that authorises erasing the key of a card we never sampled.
        if(mf_ultralight_c_recovery_nonce_is_zero(nonce)) {
            FURI_LOG_E(TAG, "Nonce %zu is all zero, refusing to judge the generator", i);
            return MfUltralightCRecoveryPrngInconclusive;
        }

        for(size_t j = 0; j < i; j++) {
            if(memcmp(
                   nonce,
                   nonces + j * MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE,
                   MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE) == 0) {
                // One repeat is already proof: a 64-bit hardware nonce does not collide.
                if(first_dup) *first_dup = i + 1;
                return MfUltralightCRecoveryPrngWeak;
            }
        }
    }

    // No repeat. Only a near-full sample is enough to call the card genuine; a short one means
    // the card kept dropping out, which says nothing either way.
    return (count >= MF_ULTRALIGHT_C_RECOVERY_PRNG_CLEAR) ? MfUltralightCRecoveryPrngGenuine :
                                                            MfUltralightCRecoveryPrngInconclusive;
}

MfUltralightCRecoveryGate
    mf_ultralight_c_recovery_gate_config(const uint8_t* config_pages, size_t config_len) {
    furi_check(config_pages || config_len == 0);

    if(config_len < MF_ULTRALIGHT_C_RECOVERY_CONFIG_SIZE) {
        FURI_LOG_E(TAG, "Config read returned %zu bytes", config_len);
        return MfUltralightCRecoveryGateReadFailed;
    }

    // Checked before anything else: an OTP-locked key cannot be rewritten, so erasing it would
    // destroy the card for good with no way back.
    if(config_pages[MF_ULTRALIGHT_C_CFG_LOCK_OFFSET] & MF_ULTRALIGHT_C_CFG_LOCK_KEY) {
        return MfUltralightCRecoveryGateKeyLocked;
    }

    if(config_pages[MF_ULTRALIGHT_C_CFG_AUTH0_OFFSET] < MF_ULTRALIGHT_C_RECOVERY_AUTH0_OPEN) {
        return MfUltralightCRecoveryGateAuth0Protected;
    }

    return MfUltralightCRecoveryGateOk;
}

MfUltralightCRecoveryGate mf_ultralight_c_recovery_gate_prng(MfUltralightCRecoveryPrng prng) {
    switch(prng) {
    case MfUltralightCRecoveryPrngWeak:
        return MfUltralightCRecoveryGateOk;
    case MfUltralightCRecoveryPrngGenuine:
        return MfUltralightCRecoveryGatePrngGenuine;
    case MfUltralightCRecoveryPrngNotAvailable:
    case MfUltralightCRecoveryPrngInconclusive:
        return MfUltralightCRecoveryGatePrngInconclusive;
    }

    // No default arm above, so a verdict added to the enum breaks the build rather than
    // silently authorising an erase.
    return MfUltralightCRecoveryGateUnknown;
}

bool mf_ultralight_c_recovery_gate_is_ok(MfUltralightCRecoveryGate gate) {
    return gate == MfUltralightCRecoveryGateOk;
}

const char* mf_ultralight_c_recovery_gate_message(MfUltralightCRecoveryGate gate) {
    // No default arm: this returns NULL for exactly one value, and NULL is what a caller reads
    // as "nothing to report, go ahead". A new refusal added to the enum must break the build
    // here rather than silently become an authorisation to erase a key.
    // Every refusal says the key is untouched. The gate runs before any page is written, so all
    // of these mean nothing happened - and read next to a warning screen that just said "the key
    // is gone", a bare "not recoverable" reads as if the card had already been destroyed.
    switch(gate) {
    case MfUltralightCRecoveryGateOk:
        return NULL;
    case MfUltralightCRecoveryGateUnknown:
        return "Card was not checked.\nKey NOT erased.";
    case MfUltralightCRecoveryGateReadFailed:
        return "Card will not show its\nconfiguration.\nKey NOT erased.";
    case MfUltralightCRecoveryGateKeyLocked:
        return "Key pages are OTP-locked.\nAttack cannot run.\nKey NOT erased.";
    case MfUltralightCRecoveryGateAuth0Protected:
        return "AUTH0 protects the key.\nNeeds a reader unlock.\nKey NOT erased.";
    case MfUltralightCRecoveryGatePrngGenuine:
        return "Genuine card: nonces do\nnot repeat. No attack.\nKey NOT erased.";
    case MfUltralightCRecoveryGatePrngInconclusive:
        return "Could not prove weak RNG.\nKey NOT erased.";
    }

    return "Unrecognised card state.\nKey NOT erased.";
}

void mf_ultralight_c_recovery_data_init(
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len,
    MfUltralightCRecoveryChip chip,
    const uint8_t* first_nonce) {
    furi_check(data);
    furi_check(uid);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(uid_len));
    furi_check(chip < MfUltralightCRecoveryChipNum);
    furi_check(first_nonce);
    furi_check(!mf_ultralight_c_recovery_nonce_is_zero(first_nonce));

    memset(data, 0, sizeof(MfUltralightCRecoveryData));
    memcpy(data->uid, uid, uid_len);
    data->uid_len = uid_len;
    data->chip = chip;
    memcpy(data->nonces[0], first_nonce, MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE);
}

void mf_ultralight_c_recovery_data_add_nonce(MfUltralightCRecoveryData* data, const uint8_t* nonce) {
    furi_check(data);
    furi_check(nonce);
    furi_check(!mf_ultralight_c_recovery_is_complete(data));
    furi_check(!mf_ultralight_c_recovery_nonce_is_zero(nonce));

    // Both in one step, so no intermediate state claims a nonce that was not sampled.
    data->wiped_pages++;
    memcpy(data->nonces[data->wiped_pages], nonce, MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE);
}

bool mf_ultralight_c_recovery_is_complete(const MfUltralightCRecoveryData* data) {
    furi_check(data);
    return data->wiped_pages == (MF_ULTRALIGHT_C_RECOVERY_STEPS - 1);
}

uint8_t mf_ultralight_c_recovery_next_key_page(const MfUltralightCRecoveryData* data) {
    furi_check(data);
    furi_check(!mf_ultralight_c_recovery_is_complete(data));
    return MF_ULTRALIGHT_C_KEY_PAGE_LAST - data->wiped_pages;
}

/**
 * After n pages are zeroed there are n + 1 nonces. A missing or zero one means the file was
 * damaged: refuse it rather than resume from a gap, because a wrong nonce makes the key
 * unrecoverable rather than merely failing to be found.
 */
static bool
    mf_ultralight_c_recovery_read_nonces(FlipperFormat* ff, MfUltralightCRecoveryData* data) {
    for(size_t i = 0; i <= data->wiped_pages; i++) {
        const char* key = mf_ultralight_c_recovery_nonce_keys[i];
        if(!flipper_format_read_hex(
               ff, key, data->nonces[i], MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE) ||
           mf_ultralight_c_recovery_nonce_is_zero(data->nonces[i])) {
            FURI_LOG_E(TAG, "Missing or empty %s", key);
            return false;
        }
    }
    return true;
}

static bool mf_ultralight_c_recovery_write_nonces(
    FlipperFormat* ff,
    const MfUltralightCRecoveryData* data) {
    for(size_t i = 0; i <= data->wiped_pages; i++) {
        const char* key = mf_ultralight_c_recovery_nonce_keys[i];
        // A zero nonce would be a collection bug that only surfaces as an unrecoverable key
        // hours later, on another device. Refuse to record it.
        if(mf_ultralight_c_recovery_nonce_is_zero(data->nonces[i])) {
            FURI_LOG_E(TAG, "Refusing to save empty %s", key);
            return false;
        }
        if(!flipper_format_write_hex(
               ff, key, data->nonces[i], MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE)) {
            return false;
        }
    }
    return true;
}

/** Everything inside the file, so save() reads as the commit protocol alone. */
static bool
    mf_ultralight_c_recovery_write_body(FlipperFormat* ff, const MfUltralightCRecoveryData* data) {
    if(!flipper_format_write_header_cstr(
           ff, MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE, MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION))
        return false;

    if(!flipper_format_write_comment_cstr(
           ff, "Ultralight-C counterfeit key recovery. The card's key is ERASED up to the") ||
       !flipper_format_write_comment_cstr(
           ff, "number of wiped pages below; these nonces are the only way to recover it."))
        return false;

    const uint32_t uid_len = data->uid_len;
    if(!flipper_format_write_uint32(ff, "UID len", &uid_len, 1) ||
       !flipper_format_write_hex(ff, "UID", data->uid, data->uid_len))
        return false;

    const uint32_t chip = data->chip;
    if(!flipper_format_write_uint32(ff, "Chip", &chip, 1) ||
       !flipper_format_write_comment_cstr(ff, mf_ultralight_c_recovery_chip_name(data->chip)))
        return false;

    const uint32_t wiped = data->wiped_pages;
    if(!flipper_format_write_uint32(ff, "Wiped pages", &wiped, 1)) return false;

    return mf_ultralight_c_recovery_write_nonces(ff, data);
}

/** Reads everything after the header; the caller has already matched the file type. */
static bool mf_ultralight_c_recovery_read_body(
    FlipperFormat* ff,
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len) {
    uint32_t stored_uid_len = 0;
    if(!flipper_format_read_uint32(ff, "UID len", &stored_uid_len, 1) ||
       !mf_ultralight_c_recovery_uid_len_valid(stored_uid_len)) {
        FURI_LOG_E(TAG, "Missing or invalid UID len");
        return false;
    }
    data->uid_len = stored_uid_len;
    if(!flipper_format_read_hex(ff, "UID", data->uid, stored_uid_len)) {
        FURI_LOG_E(TAG, "Missing UID");
        return false;
    }

    // The filename is the UID, so a mismatch means the file was renamed or hand-edited.
    if((data->uid_len != uid_len) || (memcmp(data->uid, uid, uid_len) != 0)) {
        FURI_LOG_E(TAG, "UID inside the file does not match its name");
        return false;
    }

    uint32_t chip = 0;
    if(!flipper_format_read_uint32(ff, "Chip", &chip, 1) ||
       (chip >= MfUltralightCRecoveryChipNum)) {
        FURI_LOG_E(TAG, "Missing or out-of-range Chip");
        return false;
    }
    data->chip = chip;

    uint32_t wiped = 0;
    if(!flipper_format_read_uint32(ff, "Wiped pages", &wiped, 1) ||
       (wiped >= MF_ULTRALIGHT_C_RECOVERY_STEPS)) {
        FURI_LOG_E(TAG, "Missing or out-of-range Wiped pages");
        return false;
    }
    data->wiped_pages = wiped;

    return mf_ultralight_c_recovery_read_nonces(ff, data);
}

MfUltralightCRecoveryLoad mf_ultralight_c_recovery_load(
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len) {
    furi_check(data);
    furi_check(uid);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(uid_len));

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    mf_ultralight_c_recovery_path(path, MF_ULTRALIGHT_C_RECOVERY_FOLDER, uid, uid_len);

    FlipperFormat* ff = flipper_format_buffered_file_alloc(storage);
    MfUltralightCRecoveryLoad result = MfUltralightCRecoveryLoadNone;

    do {
        // Not storage_common_exists(): it is stat() == FSE_OK, so it answers false for an
        // unmounted or faulty card exactly as it does for a file that is not there. Absence
        // here starts a fresh run, which re-samples the generator and then files nonces under
        // labels that do not match how far this card is already erased - the one outcome the
        // note below exists to prevent. mf_ultralight_c_restore_load() already draws this
        // distinction; this is the higher-stakes of the two and was missing it.
        FileInfo info;
        const FS_Error stat_error =
            storage_common_stat(storage, furi_string_get_cstr(path), &info);
        if((stat_error != FSE_OK) && (stat_error != FSE_NOT_EXIST)) {
            FURI_LOG_E(
                TAG,
                "Cannot stat %s: %s",
                furi_string_get_cstr(path),
                storage_error_get_desc(stat_error));
            result = MfUltralightCRecoveryLoadDamaged;
            break;
        }
        if(stat_error == FSE_NOT_EXIST) {
            // A leftover temporary with no live file means a save was interrupted on its very
            // first step. How far the card is erased is unknown, so this is damage, not absence.
            FuriString* tmp_path = furi_string_alloc_set(path);
            furi_string_cat_str(tmp_path, MF_ULTRALIGHT_C_RECOVERY_TMP_SUFFIX);
            if(storage_common_exists(storage, furi_string_get_cstr(tmp_path))) {
                FURI_LOG_E(TAG, "Only a temporary file exists for this card");
                result = MfUltralightCRecoveryLoadDamaged;
            }
            furi_string_free(tmp_path);
            break;
        }

        // Past here a file for this card exists, so every refusal below is damage. Reporting it
        // as absence would let the caller start over and record nonces under labels that do not
        // match how far the card is actually erased.
        result = MfUltralightCRecoveryLoadDamaged;

        if(!flipper_format_buffered_file_open_existing(ff, furi_string_get_cstr(path))) {
            FURI_LOG_E(TAG, "Cannot open %s", furi_string_get_cstr(path));
            break;
        }

        FuriString* type = furi_string_alloc();
        uint32_t version = 0;
        const bool header_ok = flipper_format_read_header(ff, type, &version) &&
                               furi_string_equal_str(type, MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE) &&
                               version == MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION;
        furi_string_free(type);
        if(!header_ok) {
            FURI_LOG_E(TAG, "Bad header or version");
            break;
        }

        MfUltralightCRecoveryData loaded = {};
        if(!mf_ultralight_c_recovery_read_body(ff, &loaded, uid, uid_len)) break;

        *data = loaded;
        result = MfUltralightCRecoveryLoadResumable;
    } while(false);

    flipper_format_buffered_file_close(ff);
    flipper_format_free(ff);
    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return result;
}

/** mkdir, saying so when it fails for a reason other than "already there". */
static void mf_ultralight_c_recovery_mkdir(Storage* storage, const char* folder) {
    // storage_simply_mkdir() is exactly this tolerance - FSE_OK or FSE_EXIST -
    // so the service answers the question and this only adds the log line.
    if(!storage_simply_mkdir(storage, folder)) {
        FURI_LOG_E(TAG, "Cannot create %s", folder);
    }
}

void mf_ultralight_c_recovery_prepare_folders(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    // Both, and from here rather than from each writer: the app writes into the restore folder
    // over RPC, and the RPC storage handler opens with FSOM_CREATE_ALWAYS, which FatFS refuses
    // with FR_NO_PATH when the parent is missing. Nothing else creates it, so on an SD card that
    // has never run this feature the app's write failed after the card's key was already erased.
    mf_ultralight_c_recovery_mkdir(storage, MF_ULTRALIGHT_C_RECOVERY_FOLDER);
    mf_ultralight_c_recovery_mkdir(storage, MF_ULTRALIGHT_C_RESTORE_FOLDER);
    furi_record_close(RECORD_STORAGE);
}

bool mf_ultralight_c_recovery_save(const MfUltralightCRecoveryData* data) {
    furi_check(data);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(data->uid_len));
    furi_check(data->wiped_pages < MF_ULTRALIGHT_C_RECOVERY_STEPS);
    furi_check(data->chip < MfUltralightCRecoveryChipNum);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    mf_ultralight_c_recovery_path(path, MF_ULTRALIGHT_C_RECOVERY_FOLDER, data->uid, data->uid_len);
    FuriString* tmp_path = furi_string_alloc_set(path);
    furi_string_cat_str(tmp_path, MF_ULTRALIGHT_C_RECOVERY_TMP_SUFFIX);

    // No mkdir here. mf_ultralight_c_recovery_prepare_folders() runs from the
    // scene's on_enter and is the only path that reaches this function, so a
    // mkdir per commit was five Storage round trips per run - each one a FatFS
    // f_mkdir that walks the parent directory off the SD to answer FR_EXIST,
    // on the poller thread with the card energised.

    // Everything goes to the temporary file first. The live file is the only copy of this card's
    // key material, so it is not touched until a complete replacement exists.
    FlipperFormat* ff = flipper_format_buffered_file_alloc(storage);
    bool written = flipper_format_buffered_file_open_always(ff, furi_string_get_cstr(tmp_path)) &&
                   mf_ultralight_c_recovery_write_body(ff, data);

    // The buffered stream flushes on close, and on FatFS the directory entry is committed there
    // too, so writes that returned success do not by themselves mean a readable file.
    if(!flipper_format_buffered_file_close(ff)) {
        FURI_LOG_E(TAG, "Close failed, %s may be truncated", furi_string_get_cstr(tmp_path));
        written = false;
    }
    flipper_format_free(ff);

    bool saved = false;
    if(written) {
        // No remove() of the live file first. storage_common_rename() is copy-then-remove
        // (storage_external_api.c), so it is not atomic and it removes an existing destination
        // itself - the extra remove bought nothing and opened the window this used to lose cards
        // through: live file gone, copy fails part way, and the only complete set of nonces was
        // the temporary that the failure path then deleted. By then do_wipe() has already zeroed
        // a key page, so the key existed nowhere at all.
        const FS_Error error = storage_common_rename(
            storage, furi_string_get_cstr(tmp_path), furi_string_get_cstr(path));
        saved = (error == FSE_OK);
        if(!saved) FURI_LOG_E(TAG, "Rename failed: %s", storage_error_get_desc(error));
    }

    if(!saved) {
        FURI_LOG_E(TAG, "Failed to save %s", furi_string_get_cstr(path));
        // The temporary is removed only when there was nothing in it worth keeping. After a
        // failed rename it may be the only complete copy, and load() reads "temporary present,
        // live file absent" as damage rather than absence precisely so that it survives to be
        // found. Deleting it here destroyed the evidence that function looks for.
        if(!written) {
            const FS_Error cleanup =
                storage_common_remove(storage, furi_string_get_cstr(tmp_path));
            if((cleanup != FSE_OK) && (cleanup != FSE_NOT_EXIST)) {
                FURI_LOG_E(
                    TAG,
                    "Could not remove %s: %s",
                    furi_string_get_cstr(tmp_path),
                    storage_error_get_desc(cleanup));
            }
        }
    }

    furi_string_free(tmp_path);
    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return saved;
}

bool mf_ultralight_c_recovery_delete(const uint8_t* uid, size_t uid_len) {
    furi_check(uid);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(uid_len));

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    mf_ultralight_c_recovery_path(path, MF_ULTRALIGHT_C_RECOVERY_FOLDER, uid, uid_len);

    const bool removed = storage_simply_remove(storage, furi_string_get_cstr(path));
    if(!removed) {
        // The file holds key material, so a failure to remove it is worth a line even though
        // the caller has already recovered the key.
        FURI_LOG_E(TAG, "Failed to delete %s", furi_string_get_cstr(path));
    }

    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return removed;
}

/** Builds the path of a card's restore file. */
static void mf_ultralight_c_restore_path(FuriString* path, const uint8_t* uid, size_t uid_len) {
    mf_ultralight_c_recovery_path(path, MF_ULTRALIGHT_C_RESTORE_FOLDER, uid, uid_len);
}

bool mf_ultralight_c_restore_exists(const uint8_t* uid, size_t uid_len) {
    furi_check(uid);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(uid_len));

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    mf_ultralight_c_restore_path(path, uid, uid_len);

    // A storage error counts as present: the entry then leads to a screen that can say what
    // went wrong, where hiding it would leave the user holding a card whose key is on an SD
    // that merely failed to mount, with nothing to click.
    FileInfo info;
    const FS_Error stat_error = storage_common_stat(storage, furi_string_get_cstr(path), &info);
    const bool exists = (stat_error != FSE_NOT_EXIST);

    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return exists;
}

MfUltralightCRestoreLoad
    mf_ultralight_c_restore_load(uint8_t* key, const uint8_t* uid, size_t uid_len) {
    furi_check(key);
    furi_check(uid);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(uid_len));

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    mf_ultralight_c_restore_path(path, uid, uid_len);

    FlipperFormat* ff = flipper_format_buffered_file_alloc(storage);
    MfUltralightCRestoreLoad result = MfUltralightCRestoreLoadNone;

    do {
        // Not storage_common_exists(): that folds "no SD card" and "corrupt filesystem" in with
        // "no such file", and this function's answer decides whether the user is told to go and
        // re-run a destructive crack. An unmounted card must not read as "no key here".
        FileInfo info;
        const FS_Error stat_error =
            storage_common_stat(storage, furi_string_get_cstr(path), &info);
        if(stat_error == FSE_NOT_EXIST) break;
        if(stat_error != FSE_OK) {
            FURI_LOG_E(
                TAG,
                "Cannot stat %s: %s",
                furi_string_get_cstr(path),
                storage_error_get_desc(stat_error));
            result = MfUltralightCRestoreLoadDamaged;
            break;
        }

        // Past here the app has written something for this card, so every refusal below is a
        // damaged file rather than "not cracked yet": reporting absence would tell the user to
        // go and crack a key the app believes it has already delivered.
        result = MfUltralightCRestoreLoadDamaged;

        if(!flipper_format_buffered_file_open_existing(ff, furi_string_get_cstr(path))) {
            FURI_LOG_E(TAG, "Cannot open %s", furi_string_get_cstr(path));
            break;
        }

        FuriString* type = furi_string_alloc();
        uint32_t version = 0;
        const bool header_ok = flipper_format_read_header(ff, type, &version) &&
                               furi_string_equal_str(type, MF_ULTRALIGHT_C_RESTORE_FILE_TYPE) &&
                               version == MF_ULTRALIGHT_C_RESTORE_FILE_VERSION;
        furi_string_free(type);
        if(!header_ok) {
            FURI_LOG_E(TAG, "Bad header or version");
            break;
        }

        uint32_t stored_uid_len = 0;
        uint8_t stored_uid[ISO14443_3A_MAX_UID_SIZE] = {};
        if(!flipper_format_read_uint32(ff, "UID len", &stored_uid_len, 1) ||
           !mf_ultralight_c_recovery_uid_len_valid(stored_uid_len) ||
           !flipper_format_read_hex(ff, "UID", stored_uid, stored_uid_len)) {
            FURI_LOG_E(TAG, "Missing or invalid UID");
            break;
        }

        // The filename is the UID, so a mismatch means the file was renamed or hand-edited, and
        // writing its key would lock this card with another card's key.
        if((stored_uid_len != uid_len) || (memcmp(stored_uid, uid, uid_len) != 0)) {
            FURI_LOG_E(TAG, "UID inside the file does not match its name");
            break;
        }

        uint8_t loaded[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {};
        if(!flipper_format_read_hex(ff, "Key", loaded, sizeof(loaded))) {
            FURI_LOG_E(TAG, "Missing Key");
            break;
        }

        // An empty key is the one wrong answer the card cannot refute: the attack leaves all
        // four key pages zeroed, so writing zeros and authenticating with them succeeds, and
        // the restore would then delete the challenges as if the real key had been recovered.
        static const uint8_t empty[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {};
        if(memcmp(loaded, empty, sizeof(empty)) == 0) {
            FURI_LOG_E(TAG, "Restore file carries an empty key");
            break;
        }

        memcpy(key, loaded, sizeof(loaded));
        result = MfUltralightCRestoreLoadOk;
    } while(false);

    flipper_format_buffered_file_close(ff);
    flipper_format_free(ff);
    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return result;
}

bool mf_ultralight_c_restore_delete(const uint8_t* uid, size_t uid_len) {
    furi_check(uid);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(uid_len));

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    mf_ultralight_c_restore_path(path, uid, uid_len);

    const bool removed = storage_simply_remove(storage, furi_string_get_cstr(path));
    if(!removed) {
        FURI_LOG_E(TAG, "Failed to delete %s", furi_string_get_cstr(path));
    }

    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return removed;
}
