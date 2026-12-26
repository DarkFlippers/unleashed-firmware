#include "nfc_supported_card_plugin.h"
#include <flipper_application/flipper_application.h>

#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>

#include <bit_lib.h>

#include "../../api/mosgortrans/mosgortrans_util.h"
#include "mf_classic_parser_util.h"
#include "plantain_parser_util.h"

#define TAG "TwoCities"

#define TWO_CITIES_TROIKA_SECTOR 8

typedef struct {
    uint64_t a;
    uint64_t b;
} MfClassicKeyPair;

static const MfClassicKeyPair two_cities_4k_keys[] = {
    {.a = 0xffffffffffff, .b = 0xffffffffffff}, {.a = 0xffffffffffff, .b = 0xffffffffffff},
    {.a = 0x2aa05ed1856f, .b = 0xeaac88e5dc99}, {.a = 0x2aa05ed1856f, .b = 0xeaac88e5dc99},
    {.a = 0xe56ac127dd45, .b = 0x19fc84a3784b}, {.a = 0x77dabc9825e1, .b = 0x9764fec3154a},
    {.a = 0x2aa05ed1856f, .b = 0xeaac88e5dc99}, {.a = 0xffffffffffff, .b = 0xffffffffffff},
    {.a = 0xa73f5dc1d333, .b = 0xe35173494a81}, {.a = 0x69a32f1c2f19, .b = 0x6b8bd9860763},
    {.a = 0xea0fd73cb149, .b = 0x29c35fa068fb}, {.a = 0xc76bf71a2509, .b = 0x9ba241db3f56},
    {.a = 0xacffffffffff, .b = 0x71f3a315ad26}, {.a = 0xffffffffffff, .b = 0xffffffffffff},
    {.a = 0xffffffffffff, .b = 0xffffffffffff}, {.a = 0x2aa05ed1856f, .b = 0xeaac88e5dc99},
    {.a = 0x72f96bdd3714, .b = 0x462225cd34cf}, {.a = 0x044ce1872bc3, .b = 0x8c90c70cff4a},
    {.a = 0xbc2d1791dec1, .b = 0xca96a487de0b}, {.a = 0x8791b2ccb5c4, .b = 0xc956c3b80da3},
    {.a = 0x8e26e45e7d65, .b = 0x8e65b3af7d22}, {.a = 0x0f318130ed18, .b = 0x0c420a20e056},
    {.a = 0x045ceca15535, .b = 0x31bec3d9e510}, {.a = 0x9d993c5d4ef4, .b = 0x86120e488abf},
    {.a = 0xc65d4eaa645b, .b = 0xb69d40d1a439}, {.a = 0x3a8a139c20b4, .b = 0x8818a9c5d406},
    {.a = 0xbaff3053b496, .b = 0x4b7cb25354d3}, {.a = 0x7413b599c4ea, .b = 0xb0a2AAF3A1BA},
    {.a = 0x0ce7cd2cc72b, .b = 0xfa1fbb3f0f1f}, {.a = 0x0be5fac8b06a, .b = 0x6f95887a4fd3},
    {.a = 0x26973ea74321, .b = 0xd27058c6e2c7}, {.a = 0xeb0a8ff88ade, .b = 0x578a9ada41e3},
    {.a = 0x7a396f0d633d, .b = 0xad2bdc097023}, {.a = 0xa3faa6daff67, .b = 0x7600e889adf9},
    {.a = 0x2aa05ed1856f, .b = 0xeaac88e5dc99}, {.a = 0x2aa05ed1856f, .b = 0xeaac88e5dc99},
    {.a = 0xa7141147d430, .b = 0xff16014fefc7}, {.a = 0x8a8d88151a00, .b = 0x038b5f9b5a2a},
    {.a = 0xb27addfb64b0, .b = 0x152fd0c420a7}, {.a = 0x7259fa0197c6, .b = 0x5583698df085},
};

bool two_cities_verify(Nfc* nfc) {
    bool verified = false;

    do {
        // A common Plantain opens with the first key, a common Troika with the second one
        if(!plantain_purse_auth(nfc)) break;

        const uint8_t block_num =
            mf_classic_get_first_block_num_of_sector(TWO_CITIES_TROIKA_SECTOR);
        MfClassicKey key = {};
        bit_lib_num_to_bytes_be(
            two_cities_4k_keys[TWO_CITIES_TROIKA_SECTOR].a, COUNT_OF(key.data), key.data);
        MfClassicError error =
            mf_classic_poller_sync_auth(nfc, block_num, &key, MfClassicKeyTypeA, NULL);
        if(error != MfClassicErrorNone) {
            FURI_LOG_D(TAG, "Failed to read block %u: %d", block_num, error);
            break;
        }

        verified = true;
    } while(false);

    return verified;
}

static bool two_cities_read(Nfc* nfc, NfcDevice* device) {
    furi_assert(nfc);
    furi_assert(device);

    bool is_read = false;

    MfClassicData* data = mf_classic_alloc();
    nfc_device_copy_data(device, NfcProtocolMfClassic, data);

    do {
        MfClassicType type = MfClassicTypeMini;
        MfClassicError error = mf_classic_poller_sync_detect_type(nfc, &type);
        if(error != MfClassicErrorNone) break;

        data->type = type;
        MfClassicDeviceKeys keys = {};
        for(size_t i = 0; i < mf_classic_get_total_sectors_num(data->type); i++) {
            bit_lib_num_to_bytes_be(
                two_cities_4k_keys[i].a, sizeof(MfClassicKey), keys.key_a[i].data);
            FURI_BIT_SET(keys.key_a_mask, i);
            bit_lib_num_to_bytes_be(
                two_cities_4k_keys[i].b, sizeof(MfClassicKey), keys.key_b[i].data);
            FURI_BIT_SET(keys.key_b_mask, i);
        }

        error = mf_classic_poller_sync_read(nfc, &keys, data);
        if(error == MfClassicErrorNotPresent) {
            FURI_LOG_W(TAG, "Failed to read data");
            break;
        }

        nfc_device_set_data(device, NfcProtocolMfClassic, data);

        // Accept a partial read only if the data sectors the parser needs were actually read;
        // otherwise report "not handled" so the app runs the nested/dict-attack tail for the rest.
        is_read = (error == MfClassicErrorNone) ||
                  (error == MfClassicErrorPartialRead &&
                   mf_classic_is_sector_read(data, PLANTAIN_PURSE_SECTOR) &&
                   mf_classic_is_sector_read(data, TWO_CITIES_TROIKA_SECTOR));
    } while(false);

    mf_classic_free(data);

    return is_read;
}

static bool two_cities_parse(const NfcDevice* device, FuriString* parsed_data) {
    furi_assert(device);

    const MfClassicData* data = nfc_device_get_data(device, NfcProtocolMfClassic);

    bool parsed = false;

    do {
        // Verify both keys, as in two_cities_verify()
        if(!plantain_has_purse_key(data)) break;
        const MfClassicSectorTrailer* sec_tr =
            mf_classic_get_sector_trailer_by_sector(data, TWO_CITIES_TROIKA_SECTOR);
        const uint64_t key =
            bit_lib_bytes_to_num_be(sec_tr->key_a.data, COUNT_OF(sec_tr->key_a.data));
        if(key != two_cities_4k_keys[TWO_CITIES_TROIKA_SECTOR].a) break;

        // The text is what counts: a card without a ticket has one, but returns false
        FuriString* troika = furi_string_alloc();
        mosgortrans_parse_transport_block(&data->block[32], troika);
        if(furi_string_empty(troika)) furi_string_set(troika, "Unknown");

        furi_string_printf(
            parsed_data, "\e#Troika\n%s\n\e#Plantain\nNumber: ", furi_string_get_cstr(troika));
        furi_string_free(troika);
        plantain_cat_card_number(parsed_data, data);

        // A known key does not mean that the block was read
        if(mf_classic_parser_block_has_data(data, 16)) {
            // Little-endian kopeks
            const uint32_t balance = bit_lib_bytes_to_num_le(data->block[16].data, 4) / 100;
            furi_string_cat_printf(parsed_data, "\nBalance: %lu RUB", balance);
        } else {
            furi_string_cat(parsed_data, "\nBalance: Unknown");
        }

        parsed = true;
    } while(false);

    return parsed;
}

/* Actual implementation of app<>plugin interface */
static const NfcSupportedCardsPlugin two_cities_plugin = {
    .protocol = NfcProtocolMfClassic,
    .verify = two_cities_verify,
    .read = two_cities_read,
    .parse = two_cities_parse,
};

/* Plugin descriptor to comply with basic plugin specification */
static const FlipperAppPluginDescriptor two_cities_plugin_descriptor = {
    .appid = NFC_SUPPORTED_CARD_PLUGIN_APP_ID,
    .ep_api_version = NFC_SUPPORTED_CARD_PLUGIN_API_VERSION,
    .entry_point = &two_cities_plugin,
};

/* Plugin entry point - must return a pointer to const descriptor  */
const FlipperAppPluginDescriptor* two_cities_plugin_ep(void) {
    return &two_cities_plugin_descriptor;
}
