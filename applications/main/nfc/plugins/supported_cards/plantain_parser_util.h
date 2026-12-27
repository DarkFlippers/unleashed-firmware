/**
 * @file plantain_parser_util.h
 * @brief Shared by the parsers of cards with a purse of Plantain, the Podorozhnik card.
 */
#pragma once

#include <bit_lib/bit_lib.h>
#include <furi/core/string.h>
#include <nfc/protocols/mf_classic/mf_classic.h>

#define PLANTAIN_PURSE_SECTOR 4
#define PLANTAIN_PURSE_KEY_A  0xe56ac127dd45

/**
 * @brief Append the card number, or "Unknown" if the UID has neither 4 nor 7 bytes.
 *
 * It is 9643 3078, the UID in decimal and a Luhn check digit, as in PodorozhnikTransitData.kt of
 * Metrodroid. A 4 byte UID gets no check digit, since the number of such cards is not documented.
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
