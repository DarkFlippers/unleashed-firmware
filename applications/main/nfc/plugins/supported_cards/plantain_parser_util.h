/**
 * @file plantain_parser_util.h
 * @brief Shared by the parsers of cards with a Plantain (Podorozhnik) purse.
 */
#pragma once

#include <bit_lib/bit_lib.h>
#include <furi/core/string.h>
#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>

#define PLANTAIN_PURSE_SECTOR 4
#define PLANTAIN_PURSE_KEY_A  0xe56ac127dd45

/** @brief Tell whether the purse sector of the card in the field opens with the Plantain key. */
static inline bool plantain_purse_auth(Nfc* nfc) {
    MfClassicKey key = {};
    bit_lib_num_to_bytes_be(PLANTAIN_PURSE_KEY_A, sizeof(key.data), key.data);
    return mf_classic_poller_sync_auth(
               nfc,
               mf_classic_get_first_block_num_of_sector(PLANTAIN_PURSE_SECTOR),
               &key,
               MfClassicKeyTypeA,
               NULL) == MfClassicErrorNone;
}

/** @brief Tell whether the purse sector of a card that was read has the Plantain key. */
static inline bool plantain_has_purse_key(const MfClassicData* data) {
    const MfClassicSectorTrailer* sec_tr =
        mf_classic_get_sector_trailer_by_sector(data, PLANTAIN_PURSE_SECTOR);
    return bit_lib_bytes_to_num_be(sec_tr->key_a.data, sizeof(sec_tr->key_a.data)) ==
           PLANTAIN_PURSE_KEY_A;
}

/**
 * @brief Append the number that is printed on the card.
 *
 * It is made of the UID, and of a Luhn check digit as in PodorozhnikTransitData.kt of Metrodroid.
 * The digit is left out for a 4 byte UID, since the number of these cards is not documented.
 *
 * @param[in,out] str string to append to.
 * @param[in] data pointer to the card data.
 */
static inline void plantain_cat_card_number(FuriString* str, const MfClassicData* data) {
    size_t uid_len = 0;
    const uint8_t* uid = mf_classic_get_uid(data, &uid_len);
    if(uid_len != 4 && uid_len != 7) {
        furi_string_cat(str, "Unknown");
        return;
    }

    FuriString* digits = furi_string_alloc_printf(
        (uid_len == 7) ? "96433078%017llu" : "96433078%llu",
        bit_lib_bytes_to_num_le(uid, uid_len));

    if(uid_len == 7) {
        const size_t len = furi_string_size(digits);
        uint8_t sum = 0;
        for(size_t i = 0; i < len; i++) {
            uint8_t digit = furi_string_get_char(digits, len - 1 - i) - '0';
            if(i % 2 == 0) digit *= 2;
            sum += digit / 10 + digit % 10;
        }
        furi_string_push_back(digits, '0' + (10 - sum % 10) % 10);
    }

    for(size_t i = 0; i < furi_string_size(digits); i++) {
        if(i > 0 && i % 4 == 0) furi_string_push_back(str, ' ');
        furi_string_push_back(str, furi_string_get_char(digits, i));
    }
    furi_string_free(digits);
}
