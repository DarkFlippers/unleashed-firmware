/**
 * @file mf_classic_parser_util.h
 * @brief Shared helpers for the Mifare Classic supported card parsers.
 */
#pragma once

#include <bit_lib/bit_lib.h>
#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>

/**
 * @brief Tell whether a sector opens with key A or, failing that, key B.
 *
 * A cheap identity check to run before mf_classic_poller_sync_read(): on a card the keys do not
 * fit, that read tries both keys on every block and costs ~1.9 s on a 1K, which every Classic card
 * without a key cache pays while NFC Read shows "Don't move".
 *
 * @param[in] nfc pointer to the Nfc instance.
 * @param[in] sector sector to authenticate to.
 * @param[in] key_a key A to try first.
 * @param[in] key_b key B to try if key A fails.
 * @returns true if either key authenticates.
 */
static inline bool mf_classic_parser_sector_auth(
    Nfc* nfc,
    uint8_t sector,
    MfClassicKey* key_a,
    MfClassicKey* key_b) {
    const uint8_t block_num = mf_classic_get_first_block_num_of_sector(sector);
    if(mf_classic_poller_sync_auth(nfc, block_num, key_a, MfClassicKeyTypeA, NULL) ==
       MfClassicErrorNone)
        return true;
    return mf_classic_poller_sync_auth(nfc, block_num, key_b, MfClassicKeyTypeB, NULL) ==
           MfClassicErrorNone;
}

/**
 * @brief Tell whether a sector opens with key A.
 *
 * @param[in] nfc pointer to the Nfc instance.
 * @param[in] sector sector to authenticate to.
 * @param[in] key_a key A to try.
 * @returns true if the key authenticates.
 */
static inline bool mf_classic_parser_key_a_auth(Nfc* nfc, uint8_t sector, uint64_t key_a) {
    MfClassicKey key = {};
    bit_lib_num_to_bytes_be(key_a, sizeof(key.data), key.data);
    return mf_classic_poller_sync_auth(
               nfc,
               mf_classic_get_first_block_num_of_sector(sector),
               &key,
               MfClassicKeyTypeA,
               NULL) == MfClassicErrorNone;
}

/**
 * @brief Tell whether the trailer of a sector holds this key A.
 *
 * @param[in] data pointer to the card data.
 * @param[in] sector sector to test.
 * @param[in] key_a key A to compare with.
 * @returns true if the keys are equal.
 */
static inline bool
    mf_classic_parser_has_key_a(const MfClassicData* data, uint8_t sector, uint64_t key_a) {
    const MfClassicSectorTrailer* sec_tr = mf_classic_get_sector_trailer_by_sector(data, sector);
    return bit_lib_bytes_to_num_be(sec_tr->key_a.data, sizeof(sec_tr->key_a.data)) == key_a;
}

/**
 * @brief Tell whether a block holds data worth rendering.
 *
 * Knowing a sector's keys does not mean its blocks were read - the two are tracked by separate
 * masks - and a block that was never read is left zero-filled. The read mask answers this, except
 * for dumps saved before the file format recorded one: mf_classic_load() wipes the mask for those
 * while keeping the bytes. Non-zero content is therefore data as well, which keeps such dumps
 * parsing. Only a block that was genuinely read may be reported as a zero.
 *
 * @param[in] data pointer to the card data.
 * @param[in] block_num block to test; one the card does not have never holds data.
 * Pass a data block, never a sector trailer: a dictionary attack writes recovered keys into a
 * trailer without marking it read, so a trailer can hold bytes that were never on the card.
 * @returns true if the block may be rendered, false if it must be treated as missing.
 */
static inline bool mf_classic_parser_block_has_data(const MfClassicData* data, uint8_t block_num) {
    if(block_num >= mf_classic_get_total_block_num(data->type)) return false;
    if(mf_classic_is_block_read(data, block_num)) return true;

    for(size_t i = 0; i < MF_CLASSIC_BLOCK_SIZE; i++) {
        if(data->block[block_num].data[i] != 0) return true;
    }
    return false;
}
