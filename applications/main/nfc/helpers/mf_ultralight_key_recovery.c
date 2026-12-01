#include "mf_ultralight_key_recovery.h"

#include <furi.h>
#include <flipper_format/flipper_format.h>
#include <nfc/helpers/iso14443_crc.h>
#include <toolbox/bit_buffer.h>

#define TAG "MfUlCKeyRecovery"

#define MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE    "Flipper Ultralight-C key recovery"
#define MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION (1)

/** Offsets into the 16-byte read of pages 0x28..0x2B. */
#define MF_ULTRALIGHT_C_RECOVERY_CONFIG_SIZE   (16)
#define MF_ULTRALIGHT_C_RECOVERY_LOCK_KEY_BYTE (1) /**< Page 0x28 byte 1. */
#define MF_ULTRALIGHT_C_RECOVERY_LOCK_KEY_MASK (0x80)
#define MF_ULTRALIGHT_C_RECOVERY_AUTH0_BYTE    (8) /**< Page 0x2A byte 0. */

/** A USCUID-UL authentication response is 0xAF + 8 bytes + 2 CRC bytes. */
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE (11)
#define MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE (9)

/**
 * Per-variant constants: received CRC XOR correct CRC. Taken from mfulc_fingerprint() in the
 * Proxmark3 client so both tools name the same variant for the same card.
 */
#define MF_ULTRALIGHT_C_RECOVERY_USCUID_V1_SIG (0x6CF3)
#define MF_ULTRALIGHT_C_RECOVERY_USCUID_V2_SIG (0xB4C5)

/** Keys in the challenge file, named after the percentage of the key still intact. */
static const char* mf_ultralight_c_recovery_nonce_keys[MF_ULTRALIGHT_C_RECOVERY_STEPS] = {
    "Challenge 100",
    "Challenge 75",
    "Challenge 50",
    "Challenge 25",
    "Challenge 0",
};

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

    // A card that rejects the malformed probe answers with a NAK, not a frame.
    if(rx_len != MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE) return false;
    if(rx[0] != 0xAF) return false;

    // Reuse the stack's own CRC rather than a second implementation here.
    BitBuffer* buf = bit_buffer_alloc(MF_ULTRALIGHT_C_RECOVERY_PROBE_RESP_SIZE);
    bit_buffer_copy_bytes(buf, rx, MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE);
    iso14443_crc_append(Iso14443CrcTypeA, buf);
    const uint8_t* correct = bit_buffer_get_data(buf) + MF_ULTRALIGHT_C_RECOVERY_PROBE_BODY_SIZE;

    const uint16_t signature = ((uint16_t)(correct[0] ^ rx[9]) << 8) | (correct[1] ^ rx[10]);
    bit_buffer_free(buf);

    // A correct CRC means a card that simply accepted the frame - not the quirk we are after.
    if(signature == 0) return false;

    if(signature == MF_ULTRALIGHT_C_RECOVERY_USCUID_V1_SIG) {
        *chip = MfUltralightCRecoveryChipUscuidUlVariant1;
    } else if(signature == MF_ULTRALIGHT_C_RECOVERY_USCUID_V2_SIG) {
        *chip = MfUltralightCRecoveryChipUscuidUlVariant2;
    } else {
        FURI_LOG_W(TAG, "Unknown USCUID-UL CRC signature %04X, please report", signature);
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
        for(size_t j = 0; j < i; j++) {
            if(memcmp(
                   nonces + i * MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE,
                   nonces + j * MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE,
                   MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE) == 0) {
                // One repeat is already proof: a 64-bit hardware nonce does not collide.
                if(first_dup) *first_dup = i + 1;
                return MfUltralightCRecoveryPrngWeak;
            }
        }
    }

    // No repeat. Only a full sample is enough to call the card genuine; a short one means the
    // card kept dropping out, which says nothing either way.
    return (count >= MF_ULTRALIGHT_C_RECOVERY_PRNG_CLEAR) ? MfUltralightCRecoveryPrngGenuine :
                                                            MfUltralightCRecoveryPrngInconclusive;
}

MfUltralightCRecoveryGate mf_ultralight_c_recovery_gate(
    const uint8_t* config_pages,
    size_t config_len,
    MfUltralightCRecoveryPrng prng) {
    furi_check(config_pages || config_len == 0);

    if(config_len < MF_ULTRALIGHT_C_RECOVERY_CONFIG_SIZE) {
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

const char* mf_ultralight_c_recovery_gate_message(MfUltralightCRecoveryGate gate) {
    switch(gate) {
    case MfUltralightCRecoveryGateReadFailed:
        return "Card did not answer.\nHold it still and retry.";
    case MfUltralightCRecoveryGateKeyLocked:
        return "Key pages are locked\nby OTP. Not recoverable.";
    case MfUltralightCRecoveryGateAuth0Protected:
        return "AUTH0 protects the key.\nNeeds a reader unlock first.";
    case MfUltralightCRecoveryGatePrngGenuine:
        return "Genuine card: nonces\ndo not repeat. No attack.";
    case MfUltralightCRecoveryGatePrngInconclusive:
        return "Could not prove weak RNG.\nRefusing to erase the key.";
    case MfUltralightCRecoveryGateOk:
    default:
        return NULL;
    }
}

MfUltralightCRecoveryLoad mf_ultralight_c_recovery_load(
    MfUltralightCRecoveryData* data,
    const uint8_t* uid,
    size_t uid_len) {
    furi_check(data);
    furi_check(uid);
    furi_check(uid_len > 0);
    furi_check(uid_len <= ISO14443_3A_MAX_UID_SIZE);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FlipperFormat* ff = flipper_format_file_alloc(storage);
    MfUltralightCRecoveryLoad result = MfUltralightCRecoveryLoadNone;

    do {
        if(!flipper_format_file_open_existing(ff, MF_ULTRALIGHT_C_RECOVERY_PATH)) break;

        FuriString* type = furi_string_alloc();
        uint32_t version = 0;
        const bool header_ok = flipper_format_read_header(ff, type, &version) &&
                               furi_string_equal_str(type, MF_ULTRALIGHT_C_RECOVERY_FILE_TYPE) &&
                               version == MF_ULTRALIGHT_C_RECOVERY_FILE_VERSION;
        furi_string_free(type);
        if(!header_ok) break;

        MfUltralightCRecoveryData loaded = {};

        uint32_t stored_uid_len = 0;
        if(!flipper_format_read_uint32(ff, "UID len", &stored_uid_len, 1)) break;
        if(stored_uid_len == 0 || stored_uid_len > ISO14443_3A_MAX_UID_SIZE) break;
        loaded.uid_len = stored_uid_len;
        if(!flipper_format_read_hex(ff, "UID", loaded.uid, stored_uid_len)) break;

        // UID first: everything after this only makes sense for the card it was collected from,
        // and the caller must be told about a mismatch before anything is overwritten.
        if(loaded.uid_len != uid_len || memcmp(loaded.uid, uid, uid_len) != 0) {
            memcpy(data->uid, loaded.uid, loaded.uid_len);
            data->uid_len = loaded.uid_len;
            result = MfUltralightCRecoveryLoadOtherCard;
            break;
        }

        uint32_t chip = 0;
        uint32_t wiped = 0;
        if(!flipper_format_read_uint32(ff, "Chip", &chip, 1)) break;
        if(!flipper_format_read_uint32(ff, "Wiped pages", &wiped, 1)) break;
        if(wiped >= MF_ULTRALIGHT_C_RECOVERY_STEPS) break;
        loaded.chip = chip;
        loaded.wiped_pages = wiped;
        // The file is written after every step, so a card with n pages zeroed has n+1 nonces.
        // A missing one means the file was truncated mid-write: refuse it rather than resume
        // from a gap, because a wrong nonce makes the key unrecoverable rather than merely
        // failing.
        bool nonces_ok = true;
        for(size_t i = 0; i <= loaded.wiped_pages; i++) {
            if(!flipper_format_read_hex(
                   ff,
                   mf_ultralight_c_recovery_nonce_keys[i],
                   loaded.nonces[i],
                   MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE)) {
                FURI_LOG_E(TAG, "Missing %s", mf_ultralight_c_recovery_nonce_keys[i]);
                nonces_ok = false;
                break;
            }
        }
        if(!nonces_ok) break;

        // The generator verdict is not stored: it describes the card, not the collection, and
        // re-testing is cheap next to erasing a key on a stale classification.
        *data = loaded;
        result = MfUltralightCRecoveryLoadSameCard;
    } while(false);

    flipper_format_free(ff);
    furi_record_close(RECORD_STORAGE);
    return result;
}

bool mf_ultralight_c_recovery_save(const MfUltralightCRecoveryData* data) {
    furi_check(data);
    furi_check(data->uid_len > 0);
    furi_check(data->uid_len <= ISO14443_3A_MAX_UID_SIZE);
    furi_check(data->wiped_pages < MF_ULTRALIGHT_C_RECOVERY_STEPS);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FlipperFormat* ff = flipper_format_file_alloc(storage);
    bool saved = false;

    do {
        if(!flipper_format_file_open_always(ff, MF_ULTRALIGHT_C_RECOVERY_PATH)) break;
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

        saved = true;
    } while(false);

    flipper_format_free(ff);
    furi_record_close(RECORD_STORAGE);

    if(!saved) {
        FURI_LOG_E(TAG, "Failed to save %s", MF_ULTRALIGHT_C_RECOVERY_PATH);
    }
    return saved;
}

bool mf_ultralight_c_recovery_delete(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const bool removed = storage_simply_remove(storage, MF_ULTRALIGHT_C_RECOVERY_PATH);
    furi_record_close(RECORD_STORAGE);
    return removed;
}
