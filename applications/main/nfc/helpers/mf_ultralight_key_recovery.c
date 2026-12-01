#include "mf_ultralight_key_recovery.h"

#include <furi.h>
#include <flipper_format/flipper_format.h>
#include <nfc/helpers/iso14443_crc.h>
#include <toolbox/bit_buffer.h>

#define TAG "MfUlCKeyRecovery"

#define MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE    "Flipper Ultralight-C key recovery"
#define MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION (1)

#define MF_ULTRALIGHT_C_RECOVERY_EXTENSION     ".nfc"
#define MF_ULTRALIGHT_C_RECOVERY_TMP_EXTENSION ".nfc.tmp"

/** Offsets into the 16-byte read of pages 0x28..0x2B. */
#define MF_ULTRALIGHT_C_RECOVERY_CONFIG_SIZE   (16)
/**
 * Page 0x28 byte 1 is Lock Byte 3 on MF0ICU2, whose bit 7 locks the key pages (0x2C..0x2F).
 * Offsets cross-checked against ulc_config_vuln() in the Proxmark3 client.
 *
 * @warning The bit position has not been exercised against a card that actually has it set; if
 * it names the wrong bit the gate passes a locked card. That direction is not destructive - the
 * key-page WRITE then simply NAKs - but it means the refusal never fires.
 */
#define MF_ULTRALIGHT_C_RECOVERY_LOCK_KEY_BYTE (1)
#define MF_ULTRALIGHT_C_RECOVERY_LOCK_KEY_MASK (0x80)
/** Page 0x2A byte 0. */
#define MF_ULTRALIGHT_C_RECOVERY_AUTH0_BYTE    (8)

/** A USCUID-UL authentication response is 0xAF + 8 bytes + 2 CRC bytes. */
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE (11)
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE (9)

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

static bool mf_ultralight_c_recovery_nonce_is_zero(const uint8_t* nonce) {
    static const uint8_t zero[MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE] = {};
    return memcmp(nonce, zero, sizeof(zero)) == 0;
}

static bool mf_ultralight_c_recovery_uid_len_valid(size_t uid_len) {
    return (uid_len == ISO14443_3A_UID_4_BYTES) || (uid_len == ISO14443_3A_UID_7_BYTES) ||
           (uid_len == ISO14443_3A_UID_10_BYTES);
}

/** Builds "<folder>/<uid hex><extension>". */
static void mf_ultralight_c_recovery_path(
    FuriString* path,
    const uint8_t* uid,
    size_t uid_len,
    const char* extension) {
    furi_string_printf(path, "%s/", MF_ULTRALIGHT_C_RECOVERY_FOLDER);
    for(size_t i = 0; i < uid_len; i++) {
        furi_string_cat_printf(path, "%02X", uid[i]);
    }
    furi_string_cat_printf(path, "%s", extension);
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
    default:
        return "unknown";
    }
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

    // Reuse the stack's own CRC rather than a second implementation here.
    BitBuffer* buf = bit_buffer_alloc(MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE);
    bit_buffer_copy_bytes(buf, rx, MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE);
    iso14443_crc_append(Iso14443CrcTypeA, buf);
    const uint8_t* correct = bit_buffer_get_data(buf) + MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE;

    const uint8_t sig_low = correct[0] ^ rx[9];
    const uint8_t sig_high = correct[1] ^ rx[10];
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

MfUltralightCRecoveryGate mf_ultralight_c_recovery_gate(
    const uint8_t* config_pages,
    size_t config_len,
    MfUltralightCRecoveryPrng prng,
    uint8_t wiped_pages) {
    furi_check(config_pages || config_len == 0);

    if(config_len < MF_ULTRALIGHT_C_RECOVERY_CONFIG_SIZE) {
        FURI_LOG_E(TAG, "Config read returned %zu of 16 bytes", config_len);
        return MfUltralightCRecoveryGateReadFailed;
    }

    // Checked before anything else: an OTP-locked key cannot be rewritten, so erasing it would
    // destroy the card for good with no way back.
    if(config_pages[MF_ULTRALIGHT_C_RECOVERY_LOCK_KEY_BYTE] &
       MF_ULTRALIGHT_C_RECOVERY_LOCK_KEY_MASK) {
        return MfUltralightCRecoveryGateKeyLocked;
    }

    if(config_pages[MF_ULTRALIGHT_C_RECOVERY_AUTH0_BYTE] < MF_ULTRALIGHT_C_RECOVERY_AUTH0_OPEN) {
        return MfUltralightCRecoveryGateAuth0Protected;
    }

    // Once a page is zeroed the decision has already been made, and the only route back is to
    // finish collecting. Refusing a resume because this session's draws were flaky would strand
    // the card with a half-erased key, so the generator check only guards the first step.
    if(wiped_pages > 0) return MfUltralightCRecoveryGateOk;

    switch(prng) {
    case MfUltralightCRecoveryPrngWeak:
        return MfUltralightCRecoveryGateOk;
    case MfUltralightCRecoveryPrngGenuine:
        return MfUltralightCRecoveryGatePrngGenuine;
    case MfUltralightCRecoveryPrngNotAvailable:
    case MfUltralightCRecoveryPrngInconclusive:
    default:
        // Erasing a card we cannot prove is attackable risks destroying a genuine one.
        return MfUltralightCRecoveryGatePrngInconclusive;
    }
}

bool mf_ultralight_c_recovery_gate_is_ok(MfUltralightCRecoveryGate gate) {
    return gate == MfUltralightCRecoveryGateOk;
}

const char* mf_ultralight_c_recovery_gate_message(MfUltralightCRecoveryGate gate) {
    // No default arm: this returns NULL for exactly one value, and NULL is what a caller reads
    // as "nothing to report, go ahead". A new refusal added to the enum must break the build
    // here rather than silently become an authorisation to erase a key.
    switch(gate) {
    case MfUltralightCRecoveryGateOk:
        return NULL;
    case MfUltralightCRecoveryGateUnknown:
        return "Card was not checked.\nRefusing to erase the key.";
    case MfUltralightCRecoveryGateReadFailed:
        return "Card did not answer fully.\nIt may be reader-locked.";
    case MfUltralightCRecoveryGateKeyLocked:
        return "Key pages are locked\nby OTP. Not recoverable.";
    case MfUltralightCRecoveryGateAuth0Protected:
        return "AUTH0 protects the key.\nNeeds a reader unlock first.";
    case MfUltralightCRecoveryGatePrngGenuine:
        return "Genuine card: nonces\ndo not repeat. No attack.";
    case MfUltralightCRecoveryGatePrngInconclusive:
        return "Could not prove weak RNG.\nRefusing to erase the key.";
    }

    return "Unrecognised card state.\nRefusing to erase the key.";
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
    data->wiped_pages = 0;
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
    return MF_ULTRALIGHT_C_RECOVERY_KEY_PAGE_HIGH - data->wiped_pages;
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
    FuriString* tmp_path = furi_string_alloc();
    mf_ultralight_c_recovery_path(path, uid, uid_len, MF_ULTRALIGHT_C_RECOVERY_EXTENSION);
    mf_ultralight_c_recovery_path(tmp_path, uid, uid_len, MF_ULTRALIGHT_C_RECOVERY_TMP_EXTENSION);

    FlipperFormat* ff = flipper_format_file_alloc(storage);
    MfUltralightCRecoveryLoad result = MfUltralightCRecoveryLoadNone;

    do {
        const bool file_exists = storage_common_exists(storage, furi_string_get_cstr(path));
        if(!file_exists) {
            // A leftover temporary with no live file means a save was interrupted on its very
            // first step. How far the card is erased is unknown, so this is damage, not absence.
            if(storage_common_exists(storage, furi_string_get_cstr(tmp_path))) {
                FURI_LOG_E(TAG, "Only a temporary file exists for this card");
                result = MfUltralightCRecoveryLoadDamaged;
            }
            break;
        }

        // Past here a file for this card exists, so every refusal below is damage. Reporting it
        // as absence would let the caller start over and record nonces under labels that do not
        // match how far the card is actually erased.
        result = MfUltralightCRecoveryLoadDamaged;

        if(!flipper_format_file_open_existing(ff, furi_string_get_cstr(path))) {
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

        uint32_t stored_uid_len = 0;
        if(!flipper_format_read_uint32(ff, "UID len", &stored_uid_len, 1) ||
           !mf_ultralight_c_recovery_uid_len_valid(stored_uid_len)) {
            FURI_LOG_E(TAG, "Missing or invalid UID len");
            break;
        }
        loaded.uid_len = stored_uid_len;
        if(!flipper_format_read_hex(ff, "UID", loaded.uid, stored_uid_len)) {
            FURI_LOG_E(TAG, "Missing UID");
            break;
        }

        // The filename is the UID, so a mismatch means the file was renamed or hand-edited.
        if((loaded.uid_len != uid_len) || (memcmp(loaded.uid, uid, uid_len) != 0)) {
            FURI_LOG_E(TAG, "UID inside the file does not match its name");
            break;
        }

        uint32_t chip = 0;
        if(!flipper_format_read_uint32(ff, "Chip", &chip, 1) ||
           (chip >= MfUltralightCRecoveryChipNum)) {
            FURI_LOG_E(TAG, "Missing or out-of-range Chip");
            break;
        }
        loaded.chip = chip;

        uint32_t wiped = 0;
        if(!flipper_format_read_uint32(ff, "Wiped pages", &wiped, 1) ||
           (wiped >= MF_ULTRALIGHT_C_RECOVERY_STEPS)) {
            FURI_LOG_E(TAG, "Missing or out-of-range Wiped pages");
            break;
        }
        loaded.wiped_pages = wiped;

        // After n pages are zeroed there are n + 1 nonces. A missing or zero one means the file
        // was damaged: refuse it rather than resume from a gap, because a wrong nonce makes the
        // key unrecoverable rather than merely failing to be found.
        bool nonces_ok = true;
        for(size_t i = 0; i <= loaded.wiped_pages; i++) {
            if(!flipper_format_read_hex(
                   ff,
                   mf_ultralight_c_recovery_nonce_keys[i],
                   loaded.nonces[i],
                   MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE) ||
               mf_ultralight_c_recovery_nonce_is_zero(loaded.nonces[i])) {
                FURI_LOG_E(TAG, "Missing or empty %s", mf_ultralight_c_recovery_nonce_keys[i]);
                nonces_ok = false;
                break;
            }
        }
        if(!nonces_ok) break;

        *data = loaded;
        result = MfUltralightCRecoveryLoadResumable;
    } while(false);

    flipper_format_free(ff);
    furi_string_free(tmp_path);
    furi_string_free(path);
    furi_record_close(RECORD_STORAGE);
    return result;
}

bool mf_ultralight_c_recovery_save(const MfUltralightCRecoveryData* data) {
    furi_check(data);
    furi_check(mf_ultralight_c_recovery_uid_len_valid(data->uid_len));
    furi_check(data->wiped_pages < MF_ULTRALIGHT_C_RECOVERY_STEPS);
    furi_check(data->chip < MfUltralightCRecoveryChipNum);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriString* path = furi_string_alloc();
    FuriString* tmp_path = furi_string_alloc();
    mf_ultralight_c_recovery_path(
        path, data->uid, data->uid_len, MF_ULTRALIGHT_C_RECOVERY_EXTENSION);
    mf_ultralight_c_recovery_path(
        tmp_path, data->uid, data->uid_len, MF_ULTRALIGHT_C_RECOVERY_TMP_EXTENSION);

    FlipperFormat* ff = flipper_format_file_alloc(storage);
    bool written = false;

    storage_common_mkdir(storage, MF_ULTRALIGHT_C_RECOVERY_FOLDER);

    do {
        // Everything goes to the temporary file first. The live file is the only copy of this
        // card's key material, so it is not touched until a complete replacement exists.
        if(!flipper_format_file_open_always(ff, furi_string_get_cstr(tmp_path))) break;
        if(!flipper_format_write_header_cstr(
               ff, MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE, MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION))
            break;

        if(!flipper_format_write_comment_cstr(
               ff, "Ultralight-C counterfeit key recovery. The card's key is ERASED up to the"))
            break;
        if(!flipper_format_write_comment_cstr(
               ff, "number of wiped pages below; these nonces are the only way to recover it."))
            break;

        const uint32_t uid_len = data->uid_len;
        if(!flipper_format_write_uint32(ff, "UID len", &uid_len, 1)) break;
        if(!flipper_format_write_hex(ff, "UID", data->uid, data->uid_len)) break;

        const uint32_t chip = data->chip;
        if(!flipper_format_write_uint32(ff, "Chip", &chip, 1)) break;
        if(!flipper_format_write_comment_cstr(ff, mf_ultralight_c_recovery_chip_name(data->chip)))
            break;

        const uint32_t wiped = data->wiped_pages;
        if(!flipper_format_write_uint32(ff, "Wiped pages", &wiped, 1)) break;

        bool nonces_ok = true;
        for(size_t i = 0; i <= data->wiped_pages; i++) {
            // A zero nonce here would be a collection bug that only shows up as an unrecoverable
            // key hours later, on another device. Refuse to record it.
            if(mf_ultralight_c_recovery_nonce_is_zero(data->nonces[i])) {
                FURI_LOG_E(
                    TAG, "Refusing to save empty %s", mf_ultralight_c_recovery_nonce_keys[i]);
                nonces_ok = false;
                break;
            }
            if(!flipper_format_write_hex(
                   ff,
                   mf_ultralight_c_recovery_nonce_keys[i],
                   data->nonces[i],
                   MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE)) {
                nonces_ok = false;
                break;
            }
        }
        if(!nonces_ok) break;

        written = true;
    } while(false);

    // On FatFS the directory entry and the last cluster are committed at close, so a close that
    // fails means the file is not readable however well the writes went.
    if(!flipper_format_file_close(ff)) {
        FURI_LOG_E(TAG, "Close failed, %s may be truncated", furi_string_get_cstr(tmp_path));
        written = false;
    }
    flipper_format_free(ff);

    bool saved = false;
    if(written) {
        storage_common_remove(storage, furi_string_get_cstr(path));
        const FS_Error error = storage_common_rename(
            storage, furi_string_get_cstr(tmp_path), furi_string_get_cstr(path));
        saved = (error == FSE_OK);
        if(!saved) {
            FURI_LOG_E(TAG, "Rename failed: %s", storage_error_get_desc(error));
        }
    }

    if(!saved) {
        FURI_LOG_E(TAG, "Failed to save %s", furi_string_get_cstr(path));
        storage_common_remove(storage, furi_string_get_cstr(tmp_path));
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
    mf_ultralight_c_recovery_path(path, uid, uid_len, MF_ULTRALIGHT_C_RECOVERY_EXTENSION);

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
