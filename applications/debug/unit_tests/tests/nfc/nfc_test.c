#include <furi.h>
#include <furi_hal.h>
#include <storage/storage.h>

#include <nfc/nfc_device.h>
#include <nfc/helpers/nfc_data_generator.h>
#include <nfc/nfc_poller.h>
#include <nfc/nfc_listener.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller_sync.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a.h>
#include <nfc/protocols/mf_desfire/mf_desfire.h>
#include <nfc/protocols/mf_desfire/mf_desfire_i.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight_poller_sync.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>
#include <nfc/protocols/felica/felica.h>
#include <nfc/protocols/felica/felica_poller_sync.h>
#include <nfc/protocols/mf_classic/mf_classic_poller.h>
#include <nfc/protocols/mf_classic/mf_classic_listener.h>
#include <nfc/protocols/mf_classic/mf_classic_nonce_i.h>
#include <nfc/helpers/crypto1.h>
#include <bit_lib/bit_lib.h>
#include <nfc/protocols/iso15693_3/iso15693_3_poller.h>
#include <nfc/protocols/slix/slix.h>
#include <nfc/protocols/slix/slix_i.h>
#include <nfc/protocols/slix/slix_poller.h>
#include <nfc/protocols/slix/slix_poller_i.h>
#include <nfc/protocols/mf_plus/mf_plus_crypto.h>
#include <nfc/protocols/texkom/texkom.h>
#include <nfc/protocols/texkom/texkom_i.h>

#include <nfc/nfc_poller.h>

#include <toolbox/keys_dict.h>
#include <nfc/nfc.h>

#include "../test.h" // IWYU pragma: keep

#define TAG "NfcTest"

#define NFC_TEST_NFC_DEV_PATH                  EXT_PATH("unit_tests/nfc/nfc_device_test.nfc")
#define NFC_APP_MF_CLASSIC_DICT_UNIT_TEST_PATH EXT_PATH("unit_tests/mf_dict.nfc")

#define NFC_TEST_FLAG_WORKER_DONE (1)

typedef enum {
    NfcTestMfClassicSendFrameTestStateAuth,
    NfcTestMfClassicSendFrameTestStateReadBlock,

    NfcTestMfClassicSendFrameTestStateFail,
    NfcTestMfClassicSendFrameTestStateSuccess,
} NfcTestMfClassicSendFrameTestState;

typedef struct {
    NfcTestMfClassicSendFrameTestState state;
    BitBuffer* tx_buf;
    BitBuffer* rx_buf;
    FuriThreadId thread_id;
} NfcTestMfClassicSendFrameTest;

typedef enum {
    NfcTestSlixPollerSetPasswordStateGetRandomNumber,
    NfcTestSlixPollerSetPasswordStateSetPassword,
} NfcTestSlixPollerSetPasswordState;

typedef struct {
    FuriThreadId thread_id;
    NfcTestSlixPollerSetPasswordState state;
    SlixRandomNumber random_number;
    SlixPassword password;
    SlixError error;
    SlixError next_error; // Of the request after SET PASSWORD
} NfcTestSlixPollerSetPasswordContext;

typedef struct {
    Storage* storage;
} NfcTest;

static NfcTest* nfc_test = NULL;

static void nfc_test_alloc(void) {
    nfc_test = malloc(sizeof(NfcTest));
    nfc_test->storage = furi_record_open(RECORD_STORAGE);
}

static void nfc_test_free(void) {
    furi_check(nfc_test);

    furi_record_close(RECORD_STORAGE);
    free(nfc_test);
    nfc_test = NULL;
}

static void nfc_test_save_and_load(NfcDevice* nfc_device_ref) {
    NfcDevice* nfc_device_dut = nfc_device_alloc();

    mu_assert(
        nfc_device_save(nfc_device_ref, NFC_TEST_NFC_DEV_PATH), "nfc_device_save() failed\r\n");

    mu_assert(
        nfc_device_load(nfc_device_dut, NFC_TEST_NFC_DEV_PATH), "nfc_device_load() failed\r\n");

    mu_assert(
        nfc_device_is_equal(nfc_device_ref, nfc_device_dut),
        "nfc_device_data_dut != nfc_device_data_ref\r\n");

    mu_assert(
        storage_simply_remove(nfc_test->storage, NFC_TEST_NFC_DEV_PATH),
        "storage_simply_remove() failed\r\n");

    nfc_device_free(nfc_device_dut);
}

static void iso14443_3a_file_test(uint8_t uid_len) {
    NfcDevice* nfc_device = nfc_device_alloc();

    Iso14443_3aData* data = iso14443_3a_alloc();
    data->uid_len = uid_len;
    furi_hal_random_fill_buf(data->uid, uid_len);
    furi_hal_random_fill_buf(data->atqa, sizeof(data->atqa));
    furi_hal_random_fill_buf(&data->sak, 1);

    nfc_device_set_data(nfc_device, NfcProtocolIso14443_3a, data);
    nfc_test_save_and_load(nfc_device);

    iso14443_3a_free(data);
    nfc_device_free(nfc_device);
}

static void nfc_file_test_with_generator(NfcDataGeneratorType type) {
    NfcDevice* nfc_device_ref = nfc_device_alloc();

    nfc_data_generator_fill_data(type, nfc_device_ref);
    nfc_test_save_and_load(nfc_device_ref);

    nfc_device_free(nfc_device_ref);
}

MU_TEST(iso14443_3a_4b_file_test) {
    iso14443_3a_file_test(4);
}

MU_TEST(iso14443_3a_7b_file_test) {
    iso14443_3a_file_test(7);
}

// Saves the device and loads it back; on success writes the loaded CL1 SAK
static bool nfc_test_sak_cl1_save_and_load(NfcDevice* nfc_device, uint8_t* sak_cl1) {
    bool success = nfc_device_save(nfc_device, NFC_TEST_NFC_DEV_PATH) &&
                   nfc_device_load(nfc_device, NFC_TEST_NFC_DEV_PATH);
    if(success) {
        const Iso14443_3aData* data = nfc_device_get_data(nfc_device, NfcProtocolIso14443_3a);
        *sak_cl1 = data->sak_cl1;
    }
    storage_simply_remove(nfc_test->storage, NFC_TEST_NFC_DEV_PATH);
    return success;
}

static bool iso14443_3a_sak_cl1_save_and_load(const Iso14443_3aData* data, uint8_t* sak_cl1) {
    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_device_set_data(nfc_device, NfcProtocolIso14443_3a, data);
    bool success = nfc_test_sak_cl1_save_and_load(nfc_device, sak_cl1);
    nfc_device_free(nfc_device);
    return success;
}

MU_TEST(iso14443_3a_sak_cl1_file_test) {
    Iso14443_3aData data = {
        .uid_len = 7,
        .uid = {0x04, 0x9D, 0xA8, 0xC2, 0xC3, 0x22, 0x90},
        .atqa = {0x44, 0x03},
        .sak = 0x20,
        .sak_cl1 = 0x24,
    };
    uint8_t sak_cl1 = 0;
    mu_assert(iso14443_3a_sak_cl1_save_and_load(&data, &sak_cl1), "save/load failed\r\n");
    mu_assert(sak_cl1 == 0x24, "CL1 SAK not restored\r\n");

    // Not written when unknown, invalid, or for a 4-byte UID
    const struct {
        uint8_t uid_len;
        uint8_t sak_cl1;
    } not_saved[] = {{7, 0x00}, {7, 0x0C}, {4, 0x24}};
    for(size_t i = 0; i < COUNT_OF(not_saved); i++) {
        Iso14443_3aData probe = data;
        probe.uid_len = not_saved[i].uid_len;
        probe.sak_cl1 = not_saved[i].sak_cl1;
        sak_cl1 = 0xFF;
        mu_assert(iso14443_3a_sak_cl1_save_and_load(&probe, &sak_cl1), "save/load failed\r\n");
        mu_assert(sak_cl1 == 0, "CL1 SAK must not be saved\r\n");
    }

    // Unknown matches any CL1 SAK, but the rest of the data must still agree
    Iso14443_3aData other = data;
    data.sak_cl1 = 0;
    mu_assert(iso14443_3a_is_equal(&data, &other), "unknown CL1 SAK must match\r\n");
    other.sak = 0x08;
    mu_assert(!iso14443_3a_is_equal(&data, &other), "different SAKs must not match\r\n");
    other.sak = data.sak;
    data.sak_cl1 = 0x04;
    mu_assert(!iso14443_3a_is_equal(&data, &other), "different CL1 SAKs must not match\r\n");
}

#define SAK_CL1_FILE_HEAD                        \
    "Filetype: Flipper NFC device\nVersion: 4\n" \
    "Device type: ISO14443-4A\nUID: 04 9D A8 C2 C3 22 90\n"
#define SAK_CL1_FILE_3A "ATQA: 03 44\nSAK: 20\n"
#define SAK_CL1_FILE_4A "T0: 75\nTA(1): 77\nTB(1): 81\nTC(1): 02\nT1...Tk: 80\n"

// Loads an ISO14443-4A file from text; on success writes its CL1 SAK and T0, read after it
static bool iso14443_3a_sak_cl1_load_text(const char* text, uint8_t* sak_cl1, uint8_t* t0) {
    File* file = storage_file_alloc(nfc_test->storage);
    bool success =
        storage_file_open(file, NFC_TEST_NFC_DEV_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS) &&
        storage_file_write(file, text, strlen(text)) == strlen(text);
    storage_file_free(file);

    NfcDevice* nfc_device = nfc_device_alloc();
    success = success && nfc_device_load(nfc_device, NFC_TEST_NFC_DEV_PATH);
    if(success) {
        const Iso14443_4aData* data = nfc_device_get_data(nfc_device, NfcProtocolIso14443_4a);
        *sak_cl1 = iso14443_4a_get_base_data(data)->sak_cl1;
        *t0 = data->ats_data.t0;
    }

    storage_simply_remove(nfc_test->storage, NFC_TEST_NFC_DEV_PATH);
    nfc_device_free(nfc_device);
    return success;
}

MU_TEST(iso14443_3a_sak_cl1_load_test) {
    const struct {
        const char* text;
        uint8_t sak_cl1;
    } cases[] = {
        // Where the firmware writes it, then hand-edited placements
        {SAK_CL1_FILE_HEAD SAK_CL1_FILE_3A "SAK CL1: 24\n" SAK_CL1_FILE_4A, 0x24},
        {SAK_CL1_FILE_HEAD SAK_CL1_FILE_3A SAK_CL1_FILE_4A "SAK CL1: 24\n", 0x24},
        {SAK_CL1_FILE_HEAD "SAK CL1: 24\n" SAK_CL1_FILE_3A SAK_CL1_FILE_4A, 0x24},
        // Bad values are dropped, the file still loads
        {SAK_CL1_FILE_HEAD SAK_CL1_FILE_3A "SAK CL1: 20\n" SAK_CL1_FILE_4A, 0},
        {SAK_CL1_FILE_HEAD SAK_CL1_FILE_3A "SAK CL1: ZZ\n" SAK_CL1_FILE_4A, 0},
        {SAK_CL1_FILE_HEAD SAK_CL1_FILE_3A "SAK CL1:\n" SAK_CL1_FILE_4A, 0},
        {SAK_CL1_FILE_HEAD SAK_CL1_FILE_3A SAK_CL1_FILE_4A, 0},
    };
    for(size_t i = 0; i < COUNT_OF(cases); i++) {
        uint8_t sak_cl1 = 0xFF;
        uint8_t t0 = 0;
        mu_assert(
            iso14443_3a_sak_cl1_load_text(cases[i].text, &sak_cl1, &t0),
            "file failed to load\r\n");
        mu_assert(sak_cl1 == cases[i].sak_cl1, "wrong CL1 SAK loaded\r\n");
        mu_assert(t0 == 0x75, "keys after the CL1 SAK not read\r\n");
    }
}

// Loads the EV1 fixture, optionally as DESFire Light; on success writes the CL1 SAK after a save
static bool mf_desfire_sak_cl1_resave(bool as_light, uint8_t* sak_cl1) {
    NfcDevice* nfc_device = nfc_device_alloc();
    bool success = nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Itso_unread_file.nfc"));
    if(success) {
        MfDesfireData* data = mf_desfire_alloc();
        mf_desfire_copy(data, nfc_device_get_data(nfc_device, NfcProtocolMfDesfire));
        if(as_light) data->version.hw_type = MF_DESFIRE_HW_TYPE_LIGHT;
        nfc_device_set_data(nfc_device, NfcProtocolMfDesfire, data);
        mf_desfire_free(data);
        success = nfc_test_sak_cl1_save_and_load(nfc_device, sak_cl1);
    }
    nfc_device_free(nfc_device);
    return success;
}

MU_TEST(mf_desfire_sak_cl1_default_test) {
    // Older files have no CL1 SAK: DESFire keeps the HAL default, Light gets 0x04
    uint8_t sak_cl1 = 0xFF;
    mu_assert(mf_desfire_sak_cl1_resave(false, &sak_cl1), "DESFire file failed\r\n");
    mu_assert(sak_cl1 == 0, "DESFire must keep the HAL default\r\n");
    sak_cl1 = 0xFF;
    mu_assert(mf_desfire_sak_cl1_resave(true, &sak_cl1), "DESFire Light file failed\r\n");
    mu_assert(sak_cl1 == 0x04, "DESFire Light must get CL1 SAK 0x04\r\n");
}

MU_TEST(mf_ultralight_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfUltralight);
}

MU_TEST(mf_ultralight_ev1_11_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfUltralightEV1_11);
}

MU_TEST(mf_ultralight_ev1_h11_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfUltralightEV1_H11);
}

MU_TEST(mf_ultralight_ev1_21_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfUltralightEV1_21);
}

MU_TEST(mf_ultralight_ev1_h21_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfUltralightEV1_H21);
}

MU_TEST(mf_ultralight_ntag_203_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAG203);
}

MU_TEST(mf_ultralight_ntag_213_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAG213);
}

MU_TEST(mf_ultralight_ntag_215_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAG215);
}

MU_TEST(mf_ultralight_ntag_216_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAG216);
}

MU_TEST(mf_ultralight_ntag_i2c_1k_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAGI2C1k);
}

MU_TEST(mf_ultralight_ntag_i2c_2k_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAGI2C2k);
}

MU_TEST(mf_ultralight_ntag_i2c_plus_1k_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAGI2CPlus1k);
}

MU_TEST(mf_ultralight_ntag_i2c_plus_2k_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeNTAGI2CPlus2k);
}

MU_TEST(mf_classic_mini_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfClassicMini);
}

MU_TEST(mf_classic_1k_4b_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfClassic1k_4b);
}

MU_TEST(mf_classic_1k_7b_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfClassic1k_7b);
}

MU_TEST(mf_classic_4k_4b_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfClassic4k_4b);
}

MU_TEST(mf_classic_4k_7b_file_test) {
    nfc_file_test_with_generator(NfcDataGeneratorTypeMfClassic4k_7b);
}

// Emulates listener_data and reads it back with the poller
static Iso14443_3aError
    iso14443_3a_read_emulated(const Iso14443_3aData* listener_data, Iso14443_3aData* poller_data) {
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcListener* iso3_listener =
        nfc_listener_alloc(listener, NfcProtocolIso14443_3a, listener_data);
    nfc_listener_start(iso3_listener, NULL, NULL);

    Iso14443_3aError error = iso14443_3a_poller_sync_read(poller, poller_data);

    nfc_listener_stop(iso3_listener);
    nfc_listener_free(iso3_listener);
    nfc_free(listener);
    nfc_free(poller);

    return error;
}

MU_TEST(iso14443_3a_reader) {
    Iso14443_3aData listener_data = {
        .uid_len = 7,
        .uid = {0x04, 0x51, 0x5C, 0xFA, 0x6F, 0x73, 0x81},
        .atqa = {0x44, 0x00},
        .sak = 0x00,
    };
    Iso14443_3aData poller_data = {};
    mu_assert(
        iso14443_3a_read_emulated(&listener_data, &poller_data) == Iso14443_3aErrorNone,
        "iso14443_3a_poller_sync_read() failed");
    mu_assert(iso14443_3a_is_equal(&poller_data, &listener_data), "Data not matches");
}

MU_TEST(iso14443_3a_sak_cl1_reader) {
    // The emulated CL1 SAK is what a reader records; an invalid one gets the default
    const uint8_t cases[][2] = {{0x24, 0x24}, {0x64, 0x64}, {0x0C, 0x04}};
    for(size_t i = 0; i < COUNT_OF(cases); i++) {
        Iso14443_3aData listener_data = {
            .uid_len = 7,
            .uid = {0x04, 0x2E, 0x45, 0x22, 0x13, 0x22, 0x90},
            .atqa = {0x44, 0x03},
            .sak = 0x20,
            .sak_cl1 = cases[i][0],
        };
        Iso14443_3aData poller_data = {};
        mu_assert(
            iso14443_3a_read_emulated(&listener_data, &poller_data) == Iso14443_3aErrorNone,
            "iso14443_3a_poller_sync_read() failed");
        mu_assert(poller_data.uid_len == 7, "7-byte UID not read");
        mu_assert(poller_data.sak_cl1 == cases[i][1], "wrong CL1 SAK emulated");
    }
}

static void mf_ultralight_reader_test(const char* path) {
    FURI_LOG_I(TAG, "Testing file: %s", path);
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    mu_assert(nfc_device_load(nfc_device, path), "nfc_device_load() failed\r\n");

    MfUltralightData* data =
        (MfUltralightData*)nfc_device_get_data(nfc_device, NfcProtocolMfUltralight);

    uint32_t features = mf_ultralight_get_feature_support_set(data->type);
    bool pwd_supported =
        mf_ultralight_support_feature(features, MfUltralightFeatureSupportPasswordAuth);
    uint8_t pwd_num = mf_ultralight_get_pwd_page_num(data->type);
    const uint8_t zero_pwd[4] = {0, 0, 0, 0};

    if(pwd_supported && !memcmp(data->page[pwd_num].data, zero_pwd, sizeof(zero_pwd))) {
        data->pages_read -= 2;
    }

    NfcListener* mfu_listener = nfc_listener_alloc(listener, NfcProtocolMfUltralight, data);

    nfc_listener_start(mfu_listener, NULL, NULL);

    MfUltralightData* mfu_data = mf_ultralight_alloc();
    MfUltralightError error = mf_ultralight_poller_sync_read_card(poller, mfu_data, NULL);
    mu_assert(error == MfUltralightErrorNone, "mf_ultralight_poller_sync_read_card() failed");

    nfc_listener_stop(mfu_listener);
    nfc_listener_free(mfu_listener);

    MfUltralightData* mfu_other_data =
        (MfUltralightData*)nfc_device_get_data(nfc_device, NfcProtocolMfUltralight);
    mu_assert(mf_ultralight_is_equal(mfu_data, mfu_other_data), "Data mismatch");

    mf_ultralight_free(mfu_data);
    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

MU_TEST(mf_ultralight_11_reader) {
    mf_ultralight_reader_test(EXT_PATH("unit_tests/nfc/Ultralight_11.nfc"));
}

MU_TEST(mf_ultralight_21_reader) {
    mf_ultralight_reader_test(EXT_PATH("unit_tests/nfc/Ultralight_21.nfc"));
}

MU_TEST(mf_ultralight_c_reader) {
    mf_ultralight_reader_test(EXT_PATH("unit_tests/nfc/Ultralight_C.nfc"));
}

MU_TEST(ntag_215_reader) {
    mf_ultralight_reader_test(EXT_PATH("unit_tests/nfc/Ntag215.nfc"));
}

MU_TEST(ntag_216_reader) {
    mf_ultralight_reader_test(EXT_PATH("unit_tests/nfc/Ntag216.nfc"));
}

MU_TEST(ntag_213_locked_reader) {
    FURI_LOG_I(TAG, "Testing Ntag215 locked file");
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDeviceData* nfc_device = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Ntag213_locked.nfc")),
        "nfc_device_load() failed\r\n");

    NfcListener* mfu_listener = nfc_listener_alloc(
        listener,
        NfcProtocolMfUltralight,
        nfc_device_get_data(nfc_device, NfcProtocolMfUltralight));
    nfc_listener_start(mfu_listener, NULL, NULL);

    MfUltralightData* mfu_data = mf_ultralight_alloc();
    MfUltralightError error = mf_ultralight_poller_sync_read_card(poller, mfu_data, NULL);
    mu_assert(error == MfUltralightErrorNone, "mf_ultralight_poller_sync_read_card() failed");

    nfc_listener_stop(mfu_listener);
    nfc_listener_free(mfu_listener);

    MfUltralightConfigPages* config = NULL;
    const MfUltralightData* mfu_ref_data =
        nfc_device_get_data(nfc_device, NfcProtocolMfUltralight);
    mu_assert(
        mf_ultralight_get_config_page(mfu_ref_data, &config),
        "mf_ultralight_get_config_page() failed");
    uint16_t pages_locked = config->auth0;

    mu_assert(mfu_data->pages_read == pages_locked, "Unexpected pages read");

    mf_ultralight_free(mfu_data);
    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

static void mf_ultralight_write(void) {
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfUltralightEV1_21, nfc_device);

    NfcListener* mfu_listener = nfc_listener_alloc(
        listener,
        NfcProtocolMfUltralight,
        nfc_device_get_data(nfc_device, NfcProtocolMfUltralight));
    nfc_listener_start(mfu_listener, NULL, NULL);

    MfUltralightData* mfu_data = mf_ultralight_alloc();

    // Initial read
    MfUltralightError error = mf_ultralight_poller_sync_read_card(poller, mfu_data, NULL);
    mu_assert(error == MfUltralightErrorNone, "mf_ultralight_poller_sync_read_card() failed");

    mu_assert(
        mf_ultralight_is_equal(mfu_data, nfc_device_get_data(nfc_device, NfcProtocolMfUltralight)),
        "Data not matches");

    // Write random data
    for(size_t i = 5; i < 15; i++) {
        MfUltralightPage page = {};
        FURI_LOG_D(TAG, "Writing page %d", i);
        furi_hal_random_fill_buf(page.data, sizeof(MfUltralightPage));
        mfu_data->page[i] = page;
        error = mf_ultralight_poller_sync_write_page(poller, i, &page);
        mu_assert(error == MfUltralightErrorNone, "mf_ultralight_poller_sync_write_page() failed");
    }

    // Verification read
    error = mf_ultralight_poller_sync_read_card(poller, mfu_data, NULL);
    mu_assert(error == MfUltralightErrorNone, "mf_ultralight_poller_sync_read_card() failed");

    nfc_listener_stop(mfu_listener);
    const MfUltralightData* mfu_listener_data =
        nfc_listener_get_data(mfu_listener, NfcProtocolMfUltralight);

    mu_assert(mf_ultralight_is_equal(mfu_data, mfu_listener_data), "Data not matches");

    nfc_listener_free(mfu_listener);
    mf_ultralight_free(mfu_data);
    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

static void mf_classic_reader(void) {
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfClassic4k_7b, nfc_device);
    NfcListener* mfc_listener = nfc_listener_alloc(
        listener, NfcProtocolMfClassic, nfc_device_get_data(nfc_device, NfcProtocolMfClassic));
    nfc_listener_start(mfc_listener, NULL, NULL);

    MfClassicBlock block = {};
    MfClassicKey key = {.data = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};

    mf_classic_poller_sync_read_block(poller, 0, &key, MfClassicKeyTypeA, &block);

    nfc_listener_stop(mfc_listener);
    nfc_listener_free(mfc_listener);

    const MfClassicData* mfc_data = nfc_device_get_data(nfc_device, NfcProtocolMfClassic);
    mu_assert(memcmp(&mfc_data->block[0], &block, sizeof(MfClassicBlock)) == 0, "Data mismatch");

    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

static void mf_classic_write(void) {
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfClassic4k_7b, nfc_device);
    NfcListener* mfc_listener = nfc_listener_alloc(
        listener, NfcProtocolMfClassic, nfc_device_get_data(nfc_device, NfcProtocolMfClassic));
    nfc_listener_start(mfc_listener, NULL, NULL);

    MfClassicBlock block_write = {};
    MfClassicBlock block_read = {};
    furi_hal_random_fill_buf(block_write.data, sizeof(MfClassicBlock));
    MfClassicKey key = {.data = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};

    mf_classic_poller_sync_write_block(poller, 1, &key, MfClassicKeyTypeA, &block_write);
    mf_classic_poller_sync_read_block(poller, 1, &key, MfClassicKeyTypeA, &block_read);

    nfc_listener_stop(mfc_listener);
    nfc_listener_free(mfc_listener);

    mu_assert(memcmp(&block_read, &block_write, sizeof(MfClassicBlock)) == 0, "Data mismatch");

    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

static void mf_classic_value_block(void) {
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfClassic4k_7b, nfc_device);
    NfcListener* mfc_listener = nfc_listener_alloc(
        listener, NfcProtocolMfClassic, nfc_device_get_data(nfc_device, NfcProtocolMfClassic));
    nfc_listener_start(mfc_listener, NULL, NULL);

    MfClassicKey key = {.data = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};

    int32_t value = 228;
    MfClassicBlock block_write = {};
    mf_classic_value_to_block(value, 1, &block_write);

    MfClassicError error = MfClassicErrorNone;
    error = mf_classic_poller_sync_write_block(poller, 1, &key, MfClassicKeyTypeA, &block_write);
    mu_assert(error == MfClassicErrorNone, "Write failed");

    int32_t data = 200;
    int32_t new_value = 0;
    error =
        mf_classic_poller_sync_change_value(poller, 1, &key, MfClassicKeyTypeA, data, &new_value);
    mu_assert(error == MfClassicErrorNone, "Value increment failed");
    mu_assert(new_value == value + data, "Value not match");

    error =
        mf_classic_poller_sync_change_value(poller, 1, &key, MfClassicKeyTypeA, -data, &new_value);
    mu_assert(error == MfClassicErrorNone, "Value decrement failed");
    mu_assert(new_value == value, "Value not match");

    nfc_listener_stop(mfc_listener);
    nfc_listener_free(mfc_listener);
    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

NfcCommand mf_classic_poller_send_frame_callback(NfcGenericEventEx event, void* context) {
    furi_check(event.poller);
    furi_check(event.parent_event_data);
    furi_check(context);

    NfcCommand command = NfcCommandContinue;
    MfClassicPoller* instance = event.poller;
    NfcTestMfClassicSendFrameTest* frame_test = context;
    Iso14443_3aPollerEvent* iso3_event = event.parent_event_data;

    MfClassicError error = MfClassicErrorNone;
    if(iso3_event->type == Iso14443_3aPollerEventTypeReady) {
        if(frame_test->state == NfcTestMfClassicSendFrameTestStateAuth) {
            MfClassicKey key = {
                .data = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
            };
            error = mf_classic_poller_auth(instance, 0, &key, MfClassicKeyTypeA, NULL, false);
            frame_test->state = (error == MfClassicErrorNone) ?
                                    NfcTestMfClassicSendFrameTestStateReadBlock :
                                    NfcTestMfClassicSendFrameTestStateFail;
        } else if(frame_test->state == NfcTestMfClassicSendFrameTestStateReadBlock) {
            do {
                const uint8_t read_block_cmd[] = {
                    0x30,
                    0x01,
                    0x8b,
                    0xb9,
                };
                bit_buffer_copy_bytes(frame_test->tx_buf, read_block_cmd, sizeof(read_block_cmd));

                error = mf_classic_poller_send_encrypted_frame(
                    instance, frame_test->tx_buf, frame_test->rx_buf, 200000);
                if(error != MfClassicErrorNone) break;
                if(bit_buffer_get_size_bytes(frame_test->rx_buf) != 18) {
                    error = MfClassicErrorProtocol;
                    break;
                }

                const uint8_t* rx_data = bit_buffer_get_data(frame_test->rx_buf);
                const uint8_t rx_data_ref[16] = {0};
                if(memcmp(rx_data, rx_data_ref, sizeof(rx_data_ref)) != 0) {
                    error = MfClassicErrorProtocol;
                    break;
                }
            } while(false);

            frame_test->state = (error == MfClassicErrorNone) ?
                                    NfcTestMfClassicSendFrameTestStateSuccess :
                                    NfcTestMfClassicSendFrameTestStateFail;
        } else if(frame_test->state == NfcTestMfClassicSendFrameTestStateSuccess) {
            command = NfcCommandStop;
        } else if(frame_test->state == NfcTestMfClassicSendFrameTestStateFail) {
            command = NfcCommandStop;
        }
    } else {
        frame_test->state = NfcTestMfClassicSendFrameTestStateFail;
        command = NfcCommandStop;
    }

    if(command == NfcCommandStop) {
        furi_thread_flags_set(frame_test->thread_id, NFC_TEST_FLAG_WORKER_DONE);
    }

    return command;
}

#define NFC_TEST_MFC_NO_NESTED (0xFF)

static const MfClassicKey mf_classic_test_key_default = {
    .data = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};
// Sector 1's key B, the only key that is not the default: shows the nested nonce follows the key
static const MfClassicKey mf_classic_test_key_b1 = {.data = {0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5}};

static MfClassicKey mf_classic_test_key(uint8_t block, MfClassicKeyType key_type) {
    if(mf_classic_get_sector_by_block(block) == 1 && key_type == MfClassicKeyTypeB) {
        return mf_classic_test_key_b1;
    }
    return mf_classic_test_key_default;
}

static uint32_t mf_classic_test_nt_next(uint32_t nt) {
    return crypto1_prng_successor(nt, MF_CLASSIC_LISTENER_NONCE_DISTANCE);
}

typedef struct {
    uint32_t cuid;
    uint8_t nested_block; // NFC_TEST_MFC_NO_NESTED: only the first AUTH
    MfClassicKeyType nested_key_type;
    uint32_t nt; // nonce of the first AUTH, to block 0
    uint32_t nt_nested; // decrypted nonce of the nested AUTH
    MfClassicError error;
    FuriThreadId thread_id;
} NfcTestMfClassicSession;

static NfcCommand mf_classic_test_session_callback(NfcGenericEventEx event, void* context) {
    NfcTestMfClassicSession* session = context;
    Iso14443_3aPollerEvent* iso14443_3a_event = event.parent_event_data;
    MfClassicPoller* poller = event.poller;

    session->error = MfClassicErrorProtocol;
    if(iso14443_3a_event->type == Iso14443_3aPollerEventTypeReady) {
        // A whole reader transaction, HALT included: the mock never turns the field off, so
        // nothing else would end a half-done AUTH before the next session
        MfClassicKey key = mf_classic_test_key_default;
        MfClassicAuthContext auth = {};
        do {
            session->error =
                mf_classic_poller_auth(poller, 0, &key, MfClassicKeyTypeA, &auth, false);
            if(session->error != MfClassicErrorNone) break;
            session->nt = bit_lib_bytes_to_num_be(auth.nt.data, sizeof(MfClassicNt));

            if(session->nested_block != NFC_TEST_MFC_NO_NESTED) {
                key = mf_classic_test_key(session->nested_block, session->nested_key_type);
                session->error = mf_classic_poller_auth_nested(
                    poller,
                    session->nested_block,
                    &key,
                    session->nested_key_type,
                    &auth,
                    false,
                    false);
                if(session->error != MfClassicErrorNone) break;
                session->nt_nested = crypto1_decrypt_nt_enc(
                    session->cuid,
                    bit_lib_bytes_to_num_be(auth.nt.data, sizeof(MfClassicNt)),
                    key);
            }

            session->error = mf_classic_poller_halt(poller);
        } while(false);
    }

    furi_thread_flags_set(session->thread_id, NFC_TEST_FLAG_WORKER_DONE);
    return NfcCommandStop;
}

typedef struct {
    Nfc* poller;
    Nfc* listener;
    NfcListener* mfc_listener;
    uint32_t cuid;
    // Checked only once the listener is stopped: an assert that returns early would leave it
    // running, and the next test's nfc_start() would crash on it
    bool session_failed;
} NfcTestMfClassicEmu;

static void mf_classic_test_emu_start(
    NfcTestMfClassicEmu* emu,
    bool configure,
    MfClassicListenerNonceMode mode,
    uint32_t static_nonce) {
    *emu = (NfcTestMfClassicEmu){
        .poller = nfc_alloc(),
        .listener = nfc_alloc(),
    };

    // 7-byte UID: the mock refuses any other
    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfClassic1k_7b, nfc_device);
    MfClassicData* data = mf_classic_alloc();
    mf_classic_copy(data, nfc_device_get_data(nfc_device, NfcProtocolMfClassic));
    nfc_device_free(nfc_device);
    mf_classic_get_sector_trailer_by_sector(data, 1)->key_b = mf_classic_test_key_b1;
    emu->cuid = iso14443_3a_get_cuid(data->iso14443_3a_data);

    emu->mfc_listener = nfc_listener_alloc(emu->listener, NfcProtocolMfClassic, data);
    mf_classic_free(data);
    if(configure) {
        mf_classic_listener_set_nonce_mode(
            nfc_listener_get_instance(emu->mfc_listener, NfcProtocolMfClassic),
            mode,
            static_nonce);
    }
    nfc_listener_start(emu->mfc_listener, NULL, NULL);
}

static void mf_classic_test_emu_stop(NfcTestMfClassicEmu* emu) {
    nfc_listener_stop(emu->mfc_listener);
    nfc_listener_free(emu->mfc_listener);
    nfc_free(emu->listener);
    nfc_free(emu->poller);
}

static NfcTestMfClassicSession mf_classic_test_emu_session(
    NfcTestMfClassicEmu* emu,
    uint8_t nested_block,
    MfClassicKeyType nested_key_type) {
    NfcTestMfClassicSession session = {
        .cuid = emu->cuid,
        .nested_block = nested_block,
        .nested_key_type = nested_key_type,
        .thread_id = furi_thread_get_current_id(),
    };

    NfcPoller* poller = nfc_poller_alloc(emu->poller, NfcProtocolMfClassic);
    nfc_poller_start_ex(poller, mf_classic_test_session_callback, &session);
    furi_thread_flags_wait(NFC_TEST_FLAG_WORKER_DONE, FuriFlagWaitAny, FuriWaitForever);
    furi_thread_flags_clear(NFC_TEST_FLAG_WORKER_DONE);
    nfc_poller_stop(poller);
    nfc_poller_free(poller);

    if(session.error != MfClassicErrorNone) emu->session_failed = true;
    return session;
}

static uint32_t mf_classic_test_emu_nt(NfcTestMfClassicEmu* emu) {
    return mf_classic_test_emu_session(emu, NFC_TEST_MFC_NO_NESTED, MfClassicKeyTypeA).nt;
}

static void mf_classic_nonce_mode_hard_check(bool configure) {
    NfcTestMfClassicEmu emu;
    mf_classic_test_emu_start(&emu, configure, MfClassicListenerNonceModeHard, 0);
    uint32_t nt[3];
    for(size_t i = 0; i < COUNT_OF(nt); i++) {
        nt[i] = mf_classic_test_emu_nt(&emu);
    }
    mf_classic_test_emu_stop(&emu);

    mu_assert(!emu.session_failed, "Reader transaction failed");
    // Random: each check fails by chance once in 2^48 runs or fewer
    mu_assert(
        !(crypto1_is_weak_prng_nonce(nt[0]) && crypto1_is_weak_prng_nonce(nt[1]) &&
          crypto1_is_weak_prng_nonce(nt[2])),
        "Hard nonces are LFSR nonces");
    mu_assert(nt[0] != nt[1] || nt[1] != nt[2], "Hard nonce repeated");
}

MU_TEST(mf_classic_nonce_mode_hard_test) {
    mf_classic_nonce_mode_hard_check(true);
}

MU_TEST(mf_classic_nonce_mode_default_test) {
    // A listener nobody configured, as every app but NFC's starts it
    mf_classic_nonce_mode_hard_check(false);
}

MU_TEST(mf_classic_nonce_mode_weak_test) {
    NfcTestMfClassicEmu emu;
    mf_classic_test_emu_start(&emu, true, MfClassicListenerNonceModeWeak, 0);
    uint32_t nt[4];
    for(size_t i = 0; i < COUNT_OF(nt); i++) {
        nt[i] = mf_classic_test_emu_nt(&emu);
    }
    const NfcTestMfClassicSession nested = mf_classic_test_emu_session(&emu, 4, MfClassicKeyTypeA);
    const uint32_t nt_after = mf_classic_test_emu_nt(&emu);
    mf_classic_test_emu_stop(&emu);

    mu_assert(!emu.session_failed, "Reader transaction failed");
    mu_assert(crypto1_is_weak_prng_nonce(nt[0]), "Not an LFSR nonce");
    for(size_t i = 1; i < COUNT_OF(nt); i++) {
        mu_assert(nt[i] == mf_classic_test_nt_next(nt[i - 1]), "Nonce off the chain");
    }
    mu_assert(nested.nt == mf_classic_test_nt_next(nt[COUNT_OF(nt) - 1]), "Nonce off the chain");
    mu_assert(
        nested.nt_nested == mf_classic_test_nt_next(nested.nt), "Nested nonce off the chain");
    mu_assert(nt_after == mf_classic_test_nt_next(nested.nt_nested), "Nonce off the chain");
}

MU_TEST(mf_classic_nonce_mode_static_test) {
    // An LFSR nonce, one that is not, and two whose next LFSR step would be the stuck state 0
    const uint32_t static_nonces[] = {0x01200145, 0xDEADBEEF, 0x00000000, 0x12340000};

    for(size_t i = 0; i < COUNT_OF(static_nonces); i++) {
        const uint32_t static_nonce = static_nonces[i];
        NfcTestMfClassicEmu emu;
        mf_classic_test_emu_start(&emu, true, MfClassicListenerNonceModeStatic, static_nonce);
        const uint32_t nt0 = mf_classic_test_emu_nt(&emu);
        const uint32_t nt1 = mf_classic_test_emu_nt(&emu);
        const NfcTestMfClassicSession nested =
            mf_classic_test_emu_session(&emu, 4, MfClassicKeyTypeA);
        const uint32_t nt_after = mf_classic_test_emu_nt(&emu);
        mf_classic_test_emu_stop(&emu);

        mu_assert(!emu.session_failed, "Reader transaction failed");
        mu_assert(nt0 == static_nonce && nt1 == static_nonce, "Static nonce changed");
        mu_assert(nested.nt == static_nonce && nt_after == static_nonce, "Static nonce changed");
        const uint32_t next = mf_classic_test_nt_next(static_nonce);
        if(next) {
            mu_assert(nested.nt_nested == next, "Nested nonce not the next LFSR step");
        } else {
            mu_assert(crypto1_is_weak_prng_nonce(nested.nt_nested), "Nested nonce stuck");
        }
    }
}

MU_TEST(mf_classic_nonce_mode_static_encrypted_test) {
    NfcTestMfClassicEmu emu;
    mf_classic_test_emu_start(&emu, true, MfClassicListenerNonceModeStaticEncrypted, 0);
    const NfcTestMfClassicSession first = mf_classic_test_emu_session(&emu, 4, MfClassicKeyTypeA);
    const uint32_t nt_after = mf_classic_test_emu_nt(&emu);
    const NfcTestMfClassicSession same_key =
        mf_classic_test_emu_session(&emu, 7, MfClassicKeyTypeA);
    const NfcTestMfClassicSession other_key =
        mf_classic_test_emu_session(&emu, 5, MfClassicKeyTypeB);
    const NfcTestMfClassicSession other_sector =
        mf_classic_test_emu_session(&emu, 8, MfClassicKeyTypeA);
    mf_classic_test_emu_stop(&emu);

    mu_assert(!emu.session_failed, "Reader transaction failed");
    mu_assert(crypto1_is_weak_prng_nonce(first.nt), "Nonce not an LFSR nonce");
    // The LFSR continues from the nested nonce
    mu_assert(nt_after == mf_classic_test_nt_next(first.nt_nested), "Nonce off the chain");
    mu_assert(same_key.nt == mf_classic_test_nt_next(nt_after), "Nonce off the chain");

    // Each nested nonce is the generator's for its sector and key, whatever the block
    const uint64_t key_default =
        bit_lib_bytes_to_num_be(mf_classic_test_key_default.data, sizeof(MfClassicKey));
    const uint64_t key_b1 =
        bit_lib_bytes_to_num_be(mf_classic_test_key_b1.data, sizeof(MfClassicKey));
    const uint16_t seed_1 = mf_classic_nonce_static_enc_seed(emu.cuid, 1);
    mu_assert(
        first.nt_nested == mf_classic_nonce_static_enc(seed_1, key_default),
        "Nested nonce not the sector's");
    mu_assert(same_key.nt_nested == first.nt_nested, "Nested nonce not static");
    mu_assert(
        other_key.nt_nested == mf_classic_nonce_static_enc(seed_1, key_b1),
        "Nested nonce not the key's");
    mu_assert(
        other_sector.nt_nested == mf_classic_nonce_static_enc(
                                      mf_classic_nonce_static_enc_seed(emu.cuid, 2), key_default),
        "Nested nonce not the sector's");
}

MU_TEST(mf_classic_nonce_static_enc_paper_test) {
    // Nonce pairs measured on FM11RF08S cards (Teuwen, eprint 2024/1275, Listing 28), each with
    // the sector seed its first nonce gives: the second nonce, under another key, is predicted
    static const struct {
        uint16_t seed;
        uint64_t key1;
        uint32_t nt1;
        uint64_t key2;
        uint32_t nt2;
    } vectors[] = {
        {0xC375, 0xFF467310CA5E, 0x5D17DB68, 0x1EBED8BB9707, 0x6CA11170}, // block 22
        {0xB16B, 0xFF467310CA5E, 0x9E5E1EF0, 0x1EBED8BB9707, 0xAFE8D4E8}, // block 57
        {0x0B2B, 0xFF467310CA5E, 0x442E6F79, 0x1EBED8BB9707, 0x7598A561}, // block 27
        {0x7EC7, 0x45E5DF1D29A2, 0x9F348F66, 0xDB1EA8E5588F, 0x9B68EAEC}, // block 12
        {0x7E84, 0x45E5DF1D29A2, 0xEC91256B, 0xDB1EA8E5588F, 0xE8CD40E1}, // block 61
        {0x702D, 0x45E5DF1D29A2, 0x9162734D, 0xDB1EA8E5588F, 0x953E16C7}, // block 36
        {0xDBE3, 0x45E5DF1D29A2, 0xDC55BEF8, 0xDB1EA8E5588F, 0xD809DB72}, // block 5
        {0x0637, 0x1D90EAB2955A, 0x9247B89C, 0x122C1C40B1CD, 0xEF6A5ECE}, // block 31
        {0xB16B, 0x1D90EAB2955A, 0xD2707A71, 0x122C1C40B1CD, 0xAF5D9C23}, // block 57
        {0x1FB3, 0x1D90EAB2955A, 0xA8BE2253, 0x122C1C40B1CD, 0xD593C401}, // block 43
        {0x7E84, 0x1D90EAB2955A, 0x0663BFAC, 0x122C1C40B1CD, 0x7B4E59FE}, // block 60
        {0x72C1, 0xA014881C0283, 0xEBFE7BA1, 0xCAA77E4E3F31, 0x31DB4220}, // block 45
        {0x7EC7, 0xA014881C0283, 0x9EAC4EA7, 0xCAA77E4E3F31, 0x44897726}, // block 13
        {0xDBE3, 0xA014881C0283, 0xDDCD7F39, 0xCAA77E4E3F31, 0x07E846B8}, // block 7
        {0xB16B, 0xA014881C0283, 0x391A2177, 0xCAA77E4E3F31, 0xE33F18F6}, // block 56
    };

    for(size_t i = 0; i < COUNT_OF(vectors); i++) {
        mu_assert(
            mf_classic_nonce_static_enc(vectors[i].seed, vectors[i].key1) == vectors[i].nt1,
            "Measured nonce not reproduced");
        mu_assert(
            mf_classic_nonce_static_enc(vectors[i].seed, vectors[i].key2) == vectors[i].nt2,
            "Measured nonce not predicted");
    }

    // Seed to state is a bijection, so exactly one seed per key gives the stuck 0: for this key
    // 4B90, which takes its neighbour's nonce instead
    const uint64_t key = 0xFFFFFFFFFFFF;
    const uint32_t nt = mf_classic_nonce_static_enc(0x4B90, key);
    mu_assert(crypto1_is_weak_prng_nonce(nt), "Zero state not replaced");
    mu_assert(nt == mf_classic_nonce_static_enc(0x4B91, key), "Zero state not replaced");
}

MU_TEST(mf_classic_send_frame_test) {
    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfClassic4k_7b, nfc_device);
    NfcListener* mfc_listener = nfc_listener_alloc(
        listener, NfcProtocolMfClassic, nfc_device_get_data(nfc_device, NfcProtocolMfClassic));
    nfc_listener_start(mfc_listener, NULL, NULL);

    NfcPoller* mfc_poller = nfc_poller_alloc(poller, NfcProtocolMfClassic);
    NfcTestMfClassicSendFrameTest context = {
        .state = NfcTestMfClassicSendFrameTestStateAuth,
        .thread_id = furi_thread_get_current_id(),
        .tx_buf = bit_buffer_alloc(32),
        .rx_buf = bit_buffer_alloc(32),
    };
    nfc_poller_start_ex(mfc_poller, mf_classic_poller_send_frame_callback, &context);

    uint32_t flag =
        furi_thread_flags_wait(NFC_TEST_FLAG_WORKER_DONE, FuriFlagWaitAny, FuriWaitForever);
    mu_assert(flag == NFC_TEST_FLAG_WORKER_DONE, "Wrong thread flag");
    nfc_poller_stop(mfc_poller);
    nfc_poller_free(mfc_poller);

    mu_assert(
        context.state == NfcTestMfClassicSendFrameTestStateSuccess, "Wrong test state at the end");

    bit_buffer_free(context.tx_buf);
    bit_buffer_free(context.rx_buf);
    nfc_listener_stop(mfc_listener);
    nfc_listener_free(mfc_listener);
    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

MU_TEST(mf_classic_dict_test) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    if(storage_common_stat(storage, NFC_APP_MF_CLASSIC_DICT_UNIT_TEST_PATH, NULL) == FSE_OK) {
        mu_assert(
            storage_simply_remove(storage, NFC_APP_MF_CLASSIC_DICT_UNIT_TEST_PATH),
            "Remove test dict failed");
    }

    KeysDict* dict = keys_dict_alloc(
        NFC_APP_MF_CLASSIC_DICT_UNIT_TEST_PATH, KeysDictModeOpenAlways, sizeof(MfClassicKey));
    mu_assert(dict != NULL, "keys_dict_alloc() failed");

    size_t dict_keys_total = keys_dict_get_total_keys(dict);
    mu_assert(dict_keys_total == 0, "keys_dict_keys_total() failed");

    const uint32_t test_key_num = 30;
    MfClassicKey* key_arr_ref = malloc(test_key_num * sizeof(MfClassicKey));
    for(size_t i = 0; i < test_key_num; i++) {
        furi_hal_random_fill_buf(key_arr_ref[i].data, sizeof(MfClassicKey));
        mu_assert(
            keys_dict_add_key(dict, key_arr_ref[i].data, sizeof(MfClassicKey)), "add key failed");

        size_t dict_keys_total = keys_dict_get_total_keys(dict);
        mu_assert(dict_keys_total == (i + 1), "keys_dict_keys_total() failed");
    }

    keys_dict_free(dict);

    dict = keys_dict_alloc(
        NFC_APP_MF_CLASSIC_DICT_UNIT_TEST_PATH, KeysDictModeOpenAlways, sizeof(MfClassicKey));
    mu_assert(dict != NULL, "keys_dict_alloc() failed");

    dict_keys_total = keys_dict_get_total_keys(dict);
    mu_assert(dict_keys_total == test_key_num, "keys_dict_keys_total() failed");

    MfClassicKey key_dut = {};
    size_t key_idx = 0;
    while(keys_dict_get_next_key(dict, key_dut.data, sizeof(MfClassicKey))) {
        mu_assert(
            memcmp(key_arr_ref[key_idx].data, key_dut.data, sizeof(MfClassicKey)) == 0,
            "Loaded key data mismatch");
        key_idx++;
    }

    uint32_t delete_keys_idx[] = {1, 3, 9, 11, 19, 27};

    for(size_t i = 0; i < COUNT_OF(delete_keys_idx); i++) {
        MfClassicKey* key = &key_arr_ref[delete_keys_idx[i]];
        mu_assert(
            keys_dict_is_key_present(dict, key->data, sizeof(MfClassicKey)),
            "keys_dict_is_key_present() failed");
        mu_assert(
            keys_dict_delete_key(dict, key->data, sizeof(MfClassicKey)),
            "keys_dict_delete_key() failed");
    }

    dict_keys_total = keys_dict_get_total_keys(dict);
    mu_assert(
        dict_keys_total == test_key_num - COUNT_OF(delete_keys_idx),
        "keys_dict_keys_total() failed");

    keys_dict_free(dict);
    free(key_arr_ref);

    mu_assert(
        storage_simply_remove(storage, NFC_APP_MF_CLASSIC_DICT_UNIT_TEST_PATH),
        "Remove test dict failed");
}

static FelicaError
    felica_do_request_response(FelicaData* felica_data, const FelicaCardKey* card_key) {
    NfcDeviceData* nfc_device = nfc_device_alloc();

    FelicaError error = FelicaErrorNone;
    if(!nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Felica.nfc"))) {
        error = FelicaErrorNotPresent;
    } else {
        Nfc* poller = nfc_alloc();
        Nfc* listener = nfc_alloc();
        NfcListener* felica_listener = nfc_listener_alloc(
            listener, NfcProtocolFelica, nfc_device_get_data(nfc_device, NfcProtocolFelica));
        nfc_listener_start(felica_listener, NULL, NULL);

        error = felica_poller_sync_read(poller, felica_data, card_key);

        nfc_listener_stop(felica_listener);
        nfc_listener_free(felica_listener);

        nfc_free(listener);
        nfc_free(poller);
    }

    nfc_device_free(nfc_device);
    return error;
}

MU_TEST(felica_read) {
    FelicaData* felica_data = felica_alloc();
    FelicaError error = felica_do_request_response(felica_data, NULL);
    mu_assert(error == FelicaErrorNone, "felica_poller() failed");
    mu_assert(felica_data->data.fs.spad[4].SF1 == 0x01, "block[4].SF1 != 0x01");
    mu_assert(felica_data->data.fs.spad[4].SF2 == 0xB1, "block[4].SF2 != 0xB1");
    const uint8_t* crc_check = felica_data->data.fs.crc_check.data;
    mu_assert(crc_check[0] == 0xA0 && crc_check[15] == 0xAF, "wrong CRC_CHECK block");

    felica_free(felica_data);
}

// Minimal check of the FeliCa file format v3: no radio involved, just parsing
MU_TEST(felica_standard_file_test) {
    NfcDevice* nfc_device = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Felica_Standard_with_keys.nfc")),
        "nfc_device_load() failed");

    const FelicaData* data = nfc_device_get_data(nfc_device, NfcProtocolFelica);
    mu_assert(data->workflow_type == FelicaStandard, "workflow_type != FelicaStandard");
    mu_assert(simple_array_get_count(data->systems) == 1, "system count != 1");

    const FelicaSystem* system = simple_array_cget(data->systems, 0);
    mu_assert(system->system_code == 0x0003, "system_code != 0x0003");
    mu_assert(system->key_version == 0x0001, "system key_version != 0x0001");

    mu_assert(simple_array_get_count(system->areas) == 1, "area count != 1");
    const FelicaArea* area = simple_array_cget(system->areas, 0);
    mu_assert(area->code == 0x0000, "area code != 0x0000");
    mu_assert(area->end_code == 0xFFFE, "area end_code != 0xFFFE");
    mu_assert(area->key_version == 0x0002, "area key_version != 0x0002");

    mu_assert(simple_array_get_count(system->services) == 2, "service count != 2");
    const FelicaService* service0 = simple_array_cget(system->services, 0);
    mu_assert(service0->code == 0x0009, "service[0] code != 0x0009");
    mu_assert(service0->key_version == 0x0003, "service[0] key_version != 0x0003");
    const FelicaService* service1 = simple_array_cget(system->services, 1);
    mu_assert(service1->code == 0x000B, "service[1] code != 0x000B");
    mu_assert(service1->key_version == 0x0004, "service[1] key_version != 0x0004");

    nfc_device_free(nfc_device);
}

// Version 2 files carry neither area end codes nor key versions
MU_TEST(felica_standard_v2_file_test) {
    NfcDevice* nfc_device = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Felica_Standard_v2.nfc")),
        "nfc_device_load() failed");

    const FelicaData* data = nfc_device_get_data(nfc_device, NfcProtocolFelica);
    mu_assert(data->workflow_type == FelicaStandard, "workflow_type != FelicaStandard");
    mu_assert(simple_array_get_count(data->systems) == 1, "system count != 1");

    const FelicaSystem* system = simple_array_cget(data->systems, 0);
    mu_assert(system->system_code == 0x0003, "system_code != 0x0003");
    mu_assert(system->key_version == FELICA_KEY_VERSION_UNKNOWN, "system key_version is known");

    mu_assert(simple_array_get_count(system->areas) == 1, "area count != 1");
    const FelicaArea* area = simple_array_cget(system->areas, 0);
    mu_assert(area->code == 0x0000, "area code != 0x0000");
    mu_assert(area->end_code == FELICA_AREA_END_CODE_UNKNOWN, "area end_code is known");
    mu_assert(area->key_version == FELICA_KEY_VERSION_UNKNOWN, "area key_version is known");
    mu_assert(area->first_idx == 0, "area first_idx != 0");
    mu_assert(area->last_idx == 1, "area last_idx != 1");

    mu_assert(simple_array_get_count(system->services) == 2, "service count != 2");
    const FelicaService* service0 = simple_array_cget(system->services, 0);
    mu_assert(service0->code == 0x0009, "service[0] code != 0x0009");
    mu_assert(service0->key_version == FELICA_KEY_VERSION_UNKNOWN, "service[0] key_version known");
    const FelicaService* service1 = simple_array_cget(system->services, 1);
    mu_assert(service1->code == 0x000B, "service[1] code != 0x000B");
    mu_assert(service1->key_version == FELICA_KEY_VERSION_UNKNOWN, "service[1] key_version known");

    mu_assert(simple_array_get_count(system->public_blocks) == 2, "public block count != 2");

    nfc_device_free(nfc_device);
}

// Version 3 files stored the root area key version in the system field, so it is not trusted
MU_TEST(felica_standard_v3_file_test) {
    NfcDevice* nfc_device = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Felica_Standard_v3.nfc")),
        "nfc_device_load() failed");

    const FelicaData* data = nfc_device_get_data(nfc_device, NfcProtocolFelica);
    mu_assert(data->workflow_type == FelicaStandard, "workflow_type != FelicaStandard");
    mu_assert(simple_array_get_count(data->systems) == 1, "system count != 1");

    const FelicaSystem* system = simple_array_cget(data->systems, 0);
    mu_assert(system->system_code == 0x0003, "system_code != 0x0003");
    mu_assert(system->key_version == FELICA_KEY_VERSION_UNKNOWN, "system key_version is known");

    mu_assert(simple_array_get_count(system->areas) == 1, "area count != 1");
    const FelicaArea* area = simple_array_cget(system->areas, 0);
    mu_assert(area->code == 0x0000, "area code != 0x0000");
    mu_assert(area->end_code == 0xFFFE, "area end_code != 0xFFFE");
    mu_assert(area->key_version == 0x0002, "area key_version != 0x0002");

    mu_assert(simple_array_get_count(system->services) == 2, "service count != 2");
    const FelicaService* service0 = simple_array_cget(system->services, 0);
    mu_assert(service0->key_version == 0x0003, "service[0] key_version != 0x0003");
    const FelicaService* service1 = simple_array_cget(system->services, 1);
    mu_assert(service1->key_version == 0x0004, "service[1] key_version != 0x0004");

    nfc_device_free(nfc_device);
}

MU_TEST(felica_oversized_lite_file_test) {
    NfcDevice* nfc_device = nfc_device_alloc();
    mu_assert(
        !nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Felica_oversized_lite.nfc")),
        "oversized FeliCa Lite file was accepted");
    nfc_device_free(nfc_device);
}

MU_TEST(felica_standard_read) {
    NfcDeviceData* nfc_device = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device, EXT_PATH("unit_tests/nfc/Felica_Standard_with_keys.nfc")),
        "nfc_device_load() failed");

    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();
    NfcListener* felica_listener = nfc_listener_alloc(
        listener, NfcProtocolFelica, nfc_device_get_data(nfc_device, NfcProtocolFelica));
    nfc_listener_start(felica_listener, NULL, NULL);

    FelicaData* felica_data = felica_alloc();
    FelicaError error = felica_poller_sync_read(poller, felica_data, NULL);

    nfc_listener_stop(felica_listener);
    nfc_listener_free(felica_listener);
    nfc_free(listener);
    nfc_free(poller);
    nfc_device_free(nfc_device);

    mu_assert(error == FelicaErrorNone, "felica_poller_sync_read() failed");
    mu_assert(simple_array_get_count(felica_data->systems) == 1, "system count != 1");

    const FelicaSystem* system = simple_array_cget(felica_data->systems, 0);
    mu_assert(system->key_version == 0x0001, "system key_version != 0x0001");

    mu_assert(simple_array_get_count(system->areas) == 1, "area count != 1");
    const FelicaArea* area = simple_array_cget(system->areas, 0);
    mu_assert(area->code == 0x0000, "area code != 0x0000");
    mu_assert(area->key_version == 0x0002, "area key_version != 0x0002");

    mu_assert(simple_array_get_count(system->services) == 2, "service count != 2");
    const FelicaService* service0 = simple_array_cget(system->services, 0);
    mu_assert(service0->code == 0x0009, "service[0] code != 0x0009");
    mu_assert(service0->key_version == 0x0003, "service[0] key_version != 0x0003");
    const FelicaService* service1 = simple_array_cget(system->services, 1);
    mu_assert(service1->code == 0x000B, "service[1] code != 0x000B");
    mu_assert(service1->key_version == 0x0004, "service[1] key_version != 0x0004");

    mu_assert(simple_array_get_count(system->public_blocks) == 2, "public block count != 2");

    const FelicaPublicBlock* pb0 = simple_array_cget(system->public_blocks, 0);
    mu_assert(pb0->service_code == 0x0009, "block[0] service_code != 0x0009");
    mu_assert(pb0->block_idx == 0, "block[0] block_idx != 0");
    static const uint8_t expected_block0[FELICA_DATA_BLOCK_SIZE] = {
        0x01,
        0x02,
        0x03,
        0x04,
        0x05,
        0x06,
        0x07,
        0x08,
        0x09,
        0x0A,
        0x0B,
        0x0C,
        0x0D,
        0x0E,
        0x0F,
        0x10};
    mu_assert(
        memcmp(pb0->block.data, expected_block0, FELICA_DATA_BLOCK_SIZE) == 0,
        "block[0] data mismatch");

    const FelicaPublicBlock* pb1 = simple_array_cget(system->public_blocks, 1);
    mu_assert(pb1->service_code == 0x000B, "block[1] service_code != 0x000B");
    mu_assert(pb1->block_idx == 0, "block[1] block_idx != 0");
    static const uint8_t expected_block1[FELICA_DATA_BLOCK_SIZE] = {
        0xA1,
        0xA2,
        0xA3,
        0xA4,
        0xA5,
        0xA6,
        0xA7,
        0xA8,
        0xA9,
        0xAA,
        0xAB,
        0xAC,
        0xAD,
        0xAE,
        0xAF,
        0xB0};
    mu_assert(
        memcmp(pb1->block.data, expected_block1, FELICA_DATA_BLOCK_SIZE) == 0,
        "block[1] data mismatch");

    felica_free(felica_data);
}

MU_TEST(felica_read_auth) {
    FelicaData* felica_data = felica_alloc();
    FelicaCardKey card_key;
    memset(card_key.data, 0xFF, FELICA_DATA_BLOCK_SIZE);

    FelicaError error = felica_do_request_response(felica_data, &card_key);
    mu_assert(error == FelicaErrorNone, "felica_poller() failed");
    mu_assert(felica_data->data.fs.spad[4].SF1 == 0x00, "block[4].SF1 != 0x00");
    mu_assert(felica_data->data.fs.spad[4].SF2 == 0x00, "block[4].SF2 != 0x00");

    felica_free(felica_data);
}

MU_TEST(slix_file_with_capabilities_test) {
    NfcDevice* nfc_device_missed_cap = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device_missed_cap, EXT_PATH("unit_tests/nfc/Slix_cap_missed.nfc")),
        "nfc_device_load() failed\r\n");

    NfcDevice* nfc_device_default_cap = nfc_device_alloc();
    mu_assert(
        nfc_device_load(nfc_device_default_cap, EXT_PATH("unit_tests/nfc/Slix_cap_default.nfc")),
        "nfc_device_load() failed\r\n");

    mu_assert(
        nfc_device_is_equal(nfc_device_missed_cap, nfc_device_default_cap),
        "nfc_device_is_equal() failed\r\n");

    nfc_device_free(nfc_device_default_cap);
    nfc_device_free(nfc_device_missed_cap);
}

NfcCommand slix_poller_set_password_callback(NfcGenericEventEx event, void* context) {
    furi_check(event.poller);
    furi_check(event.parent_event_data);
    furi_check(context);

    NfcCommand command = NfcCommandContinue;
    Iso15693_3PollerEvent* iso15_event = event.parent_event_data;
    SlixPoller* poller = event.poller;
    NfcTestSlixPollerSetPasswordContext* slix_ctx = context;

    if(iso15_event->type == Iso15693_3PollerEventTypeReady) {
        iso15693_3_copy(
            poller->data->iso15693_3_data, iso15693_3_poller_get_data(poller->iso15693_3_poller));

        if(slix_ctx->state == NfcTestSlixPollerSetPasswordStateGetRandomNumber) {
            slix_ctx->error = slix_poller_get_random_number(poller, &slix_ctx->random_number);
            if(slix_ctx->error != SlixErrorNone) {
                furi_thread_flags_set(slix_ctx->thread_id, NFC_TEST_FLAG_WORKER_DONE);
                command = NfcCommandStop;
            } else {
                slix_ctx->state = NfcTestSlixPollerSetPasswordStateSetPassword;
            }
        } else if(slix_ctx->state == NfcTestSlixPollerSetPasswordStateSetPassword) {
            slix_ctx->error = slix_poller_set_password(
                poller, SlixPasswordTypeRead, slix_ctx->password, slix_ctx->random_number);
            // Addressed, so a card in the Quiet state would answer
            slix_ctx->next_error =
                slix_poller_get_nxp_system_info(poller, &poller->data->system_info);
            furi_thread_flags_set(slix_ctx->thread_id, NFC_TEST_FLAG_WORKER_DONE);
            command = NfcCommandStop;
        }
    } else {
        slix_ctx->error = slix_process_iso15693_3_error(iso15_event->data->error);
        furi_thread_flags_set(slix_ctx->thread_id, NFC_TEST_FLAG_WORKER_DONE);
        command = NfcCommandStop;
    }

    return command;
}

static void slix_set_password_test(const char* file_path, SlixPassword pass, bool correct_pass) {
    FURI_LOG_I(TAG, "Testing file: %s", file_path);

    Nfc* poller = nfc_alloc();
    Nfc* listener = nfc_alloc();

    NfcDevice* nfc_device = nfc_device_alloc();
    mu_assert(nfc_device_load(nfc_device, file_path), "nfc_device_load() failed\r\n");

    const SlixData* slix_data = nfc_device_get_data(nfc_device, NfcProtocolSlix);
    NfcListener* slix_listener = nfc_listener_alloc(listener, NfcProtocolSlix, slix_data);
    nfc_listener_start(slix_listener, NULL, NULL);

    SlixCapabilities slix_capabilities = slix_data->capabilities;

    NfcPoller* slix_poller = nfc_poller_alloc(poller, NfcProtocolSlix);

    NfcTestSlixPollerSetPasswordContext slix_poller_context = {
        .thread_id = furi_thread_get_current_id(),
        .state = NfcTestSlixPollerSetPasswordStateGetRandomNumber,
        .password = pass,
        .error = SlixErrorNone,
    };

    nfc_poller_start_ex(slix_poller, slix_poller_set_password_callback, &slix_poller_context);

    uint32_t flag =
        furi_thread_flags_wait(NFC_TEST_FLAG_WORKER_DONE, FuriFlagWaitAny, FuriWaitForever);
    mu_assert(flag == NFC_TEST_FLAG_WORKER_DONE, "Wrong thread flag\r\n");

    nfc_poller_stop(slix_poller);
    nfc_poller_free(slix_poller);
    nfc_listener_stop(slix_listener);
    nfc_listener_free(slix_listener);

    mu_assert(
        slix_poller_context.state == NfcTestSlixPollerSetPasswordStateSetPassword,
        "Poller failed before setting password\r\n");

    if((slix_capabilities == SlixCapabilitiesAcceptAllPasswords) || (correct_pass)) {
        mu_assert(slix_poller_context.error == SlixErrorNone, "Failed to set password\r\n");
        mu_assert(slix_poller_context.next_error == SlixErrorNone, "Next request failed\r\n");
    } else {
        mu_assert(
            slix_poller_context.error == SlixErrorTimeout,
            "Must have received SlixErrorTimeout\r\n");
        mu_assert(
            slix_poller_context.next_error == SlixErrorTimeout,
            "Must be silent after a wrong password\r\n");
    }

    nfc_device_free(nfc_device);
    nfc_free(listener);
    nfc_free(poller);
}

MU_TEST(slix_set_password_default_cap_correct_pass) {
    slix_set_password_test(EXT_PATH("unit_tests/nfc/Slix_cap_default.nfc"), 0x00000000, true);
}

MU_TEST(slix_set_password_default_cap_incorrect_pass) {
    slix_set_password_test(EXT_PATH("unit_tests/nfc/Slix_cap_default.nfc"), 0x12341234, false);
}

MU_TEST(slix_set_password_access_all_passwords_cap) {
    slix_set_password_test(
        EXT_PATH("unit_tests/nfc/Slix_cap_accept_all_pass.nfc"), 0x12341234, false);
}

// AES-CMAC known-answer vectors from RFC 4493 (Appendix D.1), NIST AES-128 key. Exercises
// the empty / single-complete-block / partial-final / multi-block paths of the CMAC plus the
// cmac8 odd-index truncation used by MIFARE Plus SL3.
MU_TEST(mf_plus_crypto_cmac_rfc4493) {
    const uint8_t key[16] = {
        0x2b,
        0x7e,
        0x15,
        0x16,
        0x28,
        0xae,
        0xd2,
        0xa6,
        0xab,
        0xf7,
        0x15,
        0x88,
        0x09,
        0xcf,
        0x4f,
        0x3c};
    const uint8_t msg[64] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e,
                             0x11, 0x73, 0x93, 0x17, 0x2a, 0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03,
                             0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51, 0x30,
                             0xc8, 0x1c, 0x46, 0xa3, 0x5c, 0xe4, 0x11, 0xe5, 0xfb, 0xc1, 0x19,
                             0x1a, 0x0a, 0x52, 0xef, 0xf6, 0x9f, 0x24, 0x45, 0xdf, 0x4f, 0x9b,
                             0x17, 0xad, 0x2b, 0x41, 0x7b, 0xe6, 0x6c, 0x37, 0x10};
    const uint8_t exp0[16] = {
        0xbb,
        0x1d,
        0x69,
        0x29,
        0xe9,
        0x59,
        0x37,
        0x28,
        0x7f,
        0xa3,
        0x7d,
        0x12,
        0x9b,
        0x75,
        0x67,
        0x46};
    const uint8_t exp16[16] = {
        0x07,
        0x0a,
        0x16,
        0xb4,
        0x6b,
        0x4d,
        0x41,
        0x44,
        0xf7,
        0x9b,
        0xdd,
        0x9d,
        0xd0,
        0x4a,
        0x28,
        0x7c};
    const uint8_t exp40[16] = {
        0xdf,
        0xa6,
        0x67,
        0x47,
        0xde,
        0x9a,
        0xe6,
        0x30,
        0x30,
        0xca,
        0x32,
        0x61,
        0x14,
        0x97,
        0xc8,
        0x27};
    const uint8_t exp64[16] = {
        0x51,
        0xf0,
        0xbe,
        0xbf,
        0x7e,
        0x3b,
        0x9d,
        0x92,
        0xfc,
        0x49,
        0x74,
        0x17,
        0x79,
        0x36,
        0x3c,
        0xfe};
    uint8_t mac[16];

    mf_plus_crypto_cmac(key, msg, 0, mac);
    mu_assert(memcmp(mac, exp0, 16) == 0, "CMAC RFC4493 len=0 mismatch");
    mf_plus_crypto_cmac(key, msg, 16, mac);
    mu_assert(memcmp(mac, exp16, 16) == 0, "CMAC RFC4493 len=16 mismatch");
    mf_plus_crypto_cmac(key, msg, 40, mac);
    mu_assert(memcmp(mac, exp40, 16) == 0, "CMAC RFC4493 len=40 mismatch");
    mf_plus_crypto_cmac(key, msg, 64, mac);
    mu_assert(memcmp(mac, exp64, 16) == 0, "CMAC RFC4493 len=64 mismatch");

    // cmac8 = the 8 odd-indexed bytes of the full CMAC (checked on the len=16 vector).
    const uint8_t exp8[8] = {0x0a, 0xb4, 0x4d, 0x44, 0x9b, 0x9d, 0x4a, 0x7c};
    uint8_t mac8[8];
    mf_plus_crypto_cmac8(key, msg, 16, mac8);
    mu_assert(memcmp(mac8, exp8, 8) == 0, "cmac8 RFC4493 len=16 mismatch");
}

// Locks the data-encryption IV byte layout to the reference fork's (U-Prox-validated) layout: both
// IVs pack the little-endian {R_ctr, W_ctr} word {R_lo, R_hi, W_lo, W_hi}. Read repeats it across
// IV[0..11] with TI at IV[12..15]; write puts TI at IV[0..3] then repeats it across IV[4..15].
MU_TEST(mf_plus_crypto_data_iv_layout) {
    const uint8_t ti[4] = {0xa1, 0xa2, 0xa3, 0xa4};
    uint8_t iv[16];

    // Read-only session (W_ctr == 0, R_ctr < 256) reduces to the hardware-validated single-low-byte
    // form: R_lo at [0]/[4]/[8], TI at [12..15].
    const uint8_t exp_read[16] = {
        0x05,
        0x00,
        0x00,
        0x00,
        0x05,
        0x00,
        0x00,
        0x00,
        0x05,
        0x00,
        0x00,
        0x00,
        0xa1,
        0xa2,
        0xa3,
        0xa4};
    mf_plus_crypto_build_read_iv(ti, 0x0005, 0x0000, iv);
    mu_assert(memcmp(iv, exp_read, 16) == 0, "read IV layout mismatch");

    // Write IV (R_ctr == 0, W_ctr == 0x0007): TI at [0..3], W_lo at [6]/[10]/[14].
    const uint8_t exp_write[16] = {
        0xa1,
        0xa2,
        0xa3,
        0xa4,
        0x00,
        0x00,
        0x07,
        0x00,
        0x00,
        0x00,
        0x07,
        0x00,
        0x00,
        0x00,
        0x07,
        0x00};
    mf_plus_crypto_build_write_iv(ti, 0x0000, 0x0007, iv);
    mu_assert(memcmp(iv, exp_write, 16) == 0, "write IV layout mismatch");

    // Both counters pack little-endian in full: distinct R_ctr/W_ctr bytes land at fixed positions
    // in the repeated {R_lo, R_hi, W_lo, W_hi} word.
    const uint8_t exp_read_full[16] = {
        0x02,
        0x01,
        0x04,
        0x03,
        0x02,
        0x01,
        0x04,
        0x03,
        0x02,
        0x01,
        0x04,
        0x03,
        0xa1,
        0xa2,
        0xa3,
        0xa4};
    mf_plus_crypto_build_read_iv(ti, 0x0102, 0x0304, iv);
    mu_assert(memcmp(iv, exp_read_full, 16) == 0, "read IV counter-word mismatch");

    const uint8_t exp_write_full[16] = {
        0xa1,
        0xa2,
        0xa3,
        0xa4,
        0x02,
        0x01,
        0x04,
        0x03,
        0x02,
        0x01,
        0x04,
        0x03,
        0x02,
        0x01,
        0x04,
        0x03};
    mf_plus_crypto_build_write_iv(ti, 0x0102, 0x0304, iv);
    mu_assert(memcmp(iv, exp_write_full, 16) == 0, "write IV counter-word mismatch");
}

#define TEXKOM_TEST_FRAME_SIZE (8)
#define TEXKOM_TEST_TK13_GAPS  (127)
#define TEXKOM_TEST_TK17_GAPS  (64)
#define TEXKOM_TEST_IMPULSE    (1)
#define TEXKOM_TEST_TK13_LONG  (17)
#define TEXKOM_TEST_TK13_SHORT (7)
/* The TK13 encoder writes both gaps of every bit and drops the trailing one afterwards, so
 * it momentarily needs one more slot than it returns. */
#define TEXKOM_TEST_MAX_GAPS   (TEXKOM_TEST_TK13_GAPS + 1)

/**
 * Gap trains are built here the way a tag builds them, from the timings in the Proxmark3
 * implementation (armsrc/hfops.c, HfEncodeTkm), and then handed to our decoder. Encoding from the
 * reference and decoding with the firmware means a transcription error in either direction shows
 * up rather than cancelling out.
 *
 * Both frames below are the examples in PM3's own `hf texkom sim` help text, so their checksums
 * are reference values and not something computed by the code under test.
 */
static const uint8_t texkom_test_tk13_frame[] = {0xFF, 0xFF, 0x63, 0x8C, 0x7D, 0xC4, 0x55, 0x53};
static const uint8_t texkom_test_tk17_frame[] = {0xFF, 0xFF, 0xCA, 0x17, 0xF3, 0x1E, 0xC5, 0x12};

/** TK17 gap pairs, one per two-bit value, as low times with the impulse added back on. */
static const uint8_t texkom_test_tk17_pairs[4][2] = {
    {25, 5}, // 00
    {12, 18}, // 01
    {17, 13}, // 10
    {7, 23}, // 11
};

/** Most significant bit first, two gaps per bit, long gap first for a one. */
static size_t texkom_test_encode_tk13(const uint8_t* frame, uint8_t* gaps) {
    size_t count = 0;

    for(size_t i = 0; i < TEXKOM_TEST_FRAME_SIZE; i++) {
        for(size_t bit = 0; bit < 8; bit++) {
            const bool one = (frame[i] << bit) & 0x80;
            gaps[count++] =
                TEXKOM_TEST_IMPULSE + (one ? TEXKOM_TEST_TK13_LONG : TEXKOM_TEST_TK13_SHORT);
            gaps[count++] =
                TEXKOM_TEST_IMPULSE + (one ? TEXKOM_TEST_TK13_SHORT : TEXKOM_TEST_TK13_LONG);
        }
    }

    // The gap after the frame's final impulse falls in the pause between repetitions and is
    // never measured, which is what leaves the last bit with only one gap.
    return count - 1;
}

/** Least significant bit pair first, two gaps per pair. */
static size_t texkom_test_encode_tk17(const uint8_t* frame, uint8_t* gaps) {
    size_t count = 0;

    for(size_t i = 0; i < TEXKOM_TEST_FRAME_SIZE; i++) {
        for(size_t bit = 0; bit < 8; bit += 2) {
            const uint8_t* pair = texkom_test_tk17_pairs[(frame[i] >> bit) & 0x03];
            gaps[count++] = TEXKOM_TEST_IMPULSE + pair[0];
            gaps[count++] = TEXKOM_TEST_IMPULSE + pair[1];
        }
    }

    return count;
}

static void texkom_test_decodes_to(
    const uint8_t* gaps,
    size_t count,
    const uint8_t* frame,
    TexkomType type,
    const char* what) {
    TexkomData* data = texkom_alloc();

    mu_assert(texkom_decode_intervals(data, gaps, count), what);
    mu_assert(memcmp(data->frame, frame, TEXKOM_TEST_FRAME_SIZE) == 0, "decoded the wrong frame");
    mu_assert_int_eq(type, data->type);
    mu_assert(texkom_is_crc_valid(data), "decoded frame has a bad checksum");

    texkom_free(data);
}

static void texkom_test_rejects(const uint8_t* gaps, size_t count, const char* what) {
    TexkomData* data = texkom_alloc();

    mu_assert(!texkom_decode_intervals(data, gaps, count), what);

    texkom_free(data);
}

/* The 3DES key order the card stores is not the order the poller authenticates
 * with: each 8-byte half is reversed. Getting this wrong is the worst failure in
 * UL-C key restore, because the card takes the WRITEs and then refuses every
 * later AUTHENTICATE - the key on it is one no later run can reproduce, and the
 * challenges it was recovered from no longer describe its state. The transform
 * is its own inverse, which is what lets one function serve both directions.
 */
MU_TEST(mf_ultralight_3des_key_swap_order_test) {
    const uint8_t key[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {
        0x00,
        0x11,
        0x22,
        0x33,
        0x44,
        0x55,
        0x66,
        0x77,
        0x88,
        0x99,
        0xAA,
        0xBB,
        0xCC,
        0xDD,
        0xEE,
        0xFF};
    const uint8_t expected[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {
        0x77,
        0x66,
        0x55,
        0x44,
        0x33,
        0x22,
        0x11,
        0x00,
        0xFF,
        0xEE,
        0xDD,
        0xCC,
        0xBB,
        0xAA,
        0x99,
        0x88};

    uint8_t out[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {0};
    mf_ultralight_3des_key_swap_order(key, out);
    mu_assert(memcmp(out, expected, sizeof(out)) == 0, "Each 8-byte half reversed independently");

    /* Self-inverse: the restore scene relies on one function for both
     * directions. */
    uint8_t back[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {0};
    mf_ultralight_3des_key_swap_order(out, back);
    mu_assert(memcmp(back, key, sizeof(back)) == 0, "Swapping twice is the identity");

    /* In place, which the doc permits and the scene uses. */
    uint8_t same[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE] = {0};
    memcpy(same, key, sizeof(same));
    mf_ultralight_3des_key_swap_order(same, same);
    mu_assert(memcmp(same, expected, sizeof(same)) == 0, "in and out may be the same buffer");
}

MU_TEST(texkom_decode_tk13) {
    uint8_t gaps[TEXKOM_TEST_MAX_GAPS];
    const size_t count = texkom_test_encode_tk13(texkom_test_tk13_frame, gaps);

    mu_assert_int_eq(TEXKOM_TEST_TK13_GAPS, count);
    texkom_test_decodes_to(
        gaps, count, texkom_test_tk13_frame, TexkomTypeTk13, "TK13 did not round trip");

    // Every decoder compares gaps against each other, so a slower tag must decode the same.
    for(size_t i = 0; i < count; i++) {
        gaps[i] *= 2;
    }
    texkom_test_decodes_to(
        gaps, count, texkom_test_tk13_frame, TexkomTypeTk13, "TK13 is not scale invariant");
}

MU_TEST(texkom_decode_tk17) {
    uint8_t gaps[TEXKOM_TEST_MAX_GAPS];
    const size_t count = texkom_test_encode_tk17(texkom_test_tk17_frame, gaps);

    mu_assert_int_eq(TEXKOM_TEST_TK17_GAPS, count);
    // Covers all four bands: the UID below spans every two-bit value.
    texkom_test_decodes_to(
        gaps, count, texkom_test_tk17_frame, TexkomTypeTk17, "TK17 did not round trip");

    for(size_t i = 0; i < count; i++) {
        gaps[i] *= 4;
    }
    texkom_test_decodes_to(
        gaps, count, texkom_test_tk17_frame, TexkomTypeTk17, "TK17 is not scale invariant");
}

MU_TEST(texkom_decode_tk15) {
    uint8_t gaps[TEXKOM_TEST_MAX_GAPS];
    const size_t count = texkom_test_encode_tk13(texkom_test_tk13_frame, gaps);

    // TK15 is the same coding with timings too ragged for absolute thresholds. Gaps merely one
    // apart are not enough to get there - the TK13 decoder still separates those - so pull some
    // long gaps to the midpoint, which lands outside *both* tolerance bands. That makes this test
    // depend on the (hi - low) / 3 + 1 tolerance in texkom_decode_tk13: widen that divisor and
    // this fails rather than the decoder. The final gap is left alone, since it is the only
    // evidence for the last bit and jittering it legitimately flips that bit.
    for(size_t i = 0; i + 1 < count; i += 9) {
        if(gaps[i] == TEXKOM_TEST_IMPULSE + TEXKOM_TEST_TK13_LONG) {
            gaps[i] = (TEXKOM_TEST_TK13_LONG + TEXKOM_TEST_TK13_SHORT) / 2 + TEXKOM_TEST_IMPULSE;
        }
    }

    texkom_test_decodes_to(
        gaps, count, texkom_test_tk13_frame, TexkomTypeTk15, "TK15 fallback did not round trip");
}

MU_TEST(texkom_decode_mmbit) {
    // MMBIT keeps FF in the type byte and the one after it, leaving 3 bytes of UID at offset 4
    // and a checksum in the high nibble only.
    uint8_t frame[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x12, 0x34, 0x56, 0x0A};
    TexkomData* data = texkom_alloc();

    data->type = TexkomTypeMmbit;
    memcpy(data->frame, frame, sizeof(frame));

    // The low nibble is payload, not checksum: it must survive an update and be ignored by the
    // check.
    texkom_update_crc(data);
    mu_assert_int_eq(0x0A, data->frame[7] & 0x0F);
    mu_assert(texkom_is_crc_valid(data), "MMBIT checksum rejected its own value");

    frame[7] = data->frame[7];
    texkom_free(data);

    uint8_t gaps[TEXKOM_TEST_MAX_GAPS];
    const size_t count = texkom_test_encode_tk13(frame, gaps);
    texkom_test_decodes_to(gaps, count, frame, TexkomTypeMmbit, "MMBIT did not round trip");
}

MU_TEST(texkom_decode_rejects_junk) {
    uint8_t gaps[TEXKOM_TEST_MAX_GAPS];
    size_t count = texkom_test_encode_tk13(texkom_test_tk13_frame, gaps);

    // One gap short of a TK13 frame is refused by the length gate before any decoder runs, which
    // is also what stops a short capture reaching the decoders' furi_check on the count.
    texkom_test_rejects(gaps, count - 1, "accepted a frame one gap short");

    // Gaps that all classify the same way cannot carry bits.
    memset(gaps, 10, sizeof(gaps));
    texkom_test_rejects(gaps, count, "accepted uniform gaps");

    // A frame whose preamble is not FF FF is noise, however well formed the gaps are.
    uint8_t bad_preamble[TEXKOM_TEST_FRAME_SIZE];
    memcpy(bad_preamble, texkom_test_tk13_frame, sizeof(bad_preamble));
    bad_preamble[0] = 0x7F;
    count = texkom_test_encode_tk13(bad_preamble, gaps);
    texkom_test_rejects(gaps, count, "accepted a frame without the preamble");

    // A type byte naming no known variant is rejected rather than saved as "unknown".
    uint8_t bad_type[TEXKOM_TEST_FRAME_SIZE];
    memcpy(bad_type, texkom_test_tk13_frame, sizeof(bad_type));
    bad_type[2] = 0x42;
    count = texkom_test_encode_tk13(bad_type, gaps);
    texkom_test_rejects(gaps, count, "accepted a frame with an unknown type byte");

    // TK17 pairs always span the same total; a lopsided split is none of the four bands.
    count = texkom_test_encode_tk17(texkom_test_tk17_frame, gaps);
    gaps[0] = 29;
    gaps[1] = 1;
    texkom_test_rejects(gaps, count, "accepted a lopsided TK17 pair");

    // A frame must name a variant that uses the coding it arrived in. This is the invariant that
    // lets everything downstream read the variant off the type byte, so both directions of
    // disagreement have to be refused.
    count = texkom_test_encode_tk17(texkom_test_tk13_frame, gaps);
    texkom_test_rejects(gaps, count, "accepted a TK13 type byte in TK17 coding");

    count = texkom_test_encode_tk13(texkom_test_tk17_frame, gaps);
    texkom_test_rejects(gaps, count, "accepted a TK17 type byte in TK13 coding");
}

MU_TEST(texkom_crc_reference_values) {
    TexkomData* data = texkom_alloc();

    // Both checksums below come from PM3's own help text, so they are reference values.
    data->type = TexkomTypeTk13;
    memcpy(data->frame, texkom_test_tk13_frame, TEXKOM_TEST_FRAME_SIZE);
    mu_assert(texkom_is_crc_valid(data), "TK13 reference checksum rejected");

    data->frame[3] ^= 0xFF;
    mu_assert(!texkom_is_crc_valid(data), "TK13 checksum accepted a changed UID");

    data->type = TexkomTypeTk17;
    memcpy(data->frame, texkom_test_tk17_frame, TEXKOM_TEST_FRAME_SIZE);
    mu_assert(texkom_is_crc_valid(data), "TK17 reference checksum rejected");

    data->frame[6] ^= 0xFF;
    mu_assert(!texkom_is_crc_valid(data), "TK17 checksum accepted a changed UID");

    // MMBIT has no reference frame in PM3's help text, so this literal is the only place the
    // expected value lives: nibble XOR of 12 34 56, inverted, in the high nibble.
    const uint8_t mmbit[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x12, 0x34, 0x56, 0x00};
    data->type = TexkomTypeMmbit;
    memcpy(data->frame, mmbit, sizeof(mmbit));
    texkom_update_crc(data);
    mu_assert_int_eq(0x80, data->frame[7]);

    texkom_free(data);
}

MU_TEST(texkom_expected_crc) {
    TexkomData* data = texkom_alloc();
    uint8_t expected = 0;

    // The info screen prints this against the stored byte, so it has to be the whole byte and it
    // has to agree with what texkom_update_crc() would write.
    data->type = TexkomTypeTk13;
    memcpy(data->frame, texkom_test_tk13_frame, TEXKOM_TEST_FRAME_SIZE);
    const uint8_t stored = data->frame[TEXKOM_TEST_FRAME_SIZE - 1];
    data->frame[TEXKOM_TEST_FRAME_SIZE - 1] ^= 0xFF;
    mu_assert(texkom_get_expected_crc(data, &expected), "TK13 has no expected checksum");
    mu_assert_int_eq(stored, expected);

    // MMBIT owns only the high nibble, so the low one has to come back as it is stored - that is
    // what makes the printed byte comparable with the frame.
    const uint8_t mmbit[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x12, 0x34, 0x56, 0x0A};
    data->type = TexkomTypeMmbit;
    memcpy(data->frame, mmbit, sizeof(mmbit));
    mu_assert(texkom_get_expected_crc(data, &expected), "MMBIT has no expected checksum");
    mu_assert_int_eq(0x8A, expected);

    // A variant with no checksum says so rather than making one up.
    data->type = TexkomTypeUnknown;
    mu_assert(!texkom_get_expected_crc(data, &expected), "Unknown invented a checksum");

    texkom_free(data);
}

MU_TEST(texkom_make_blank_frames) {
    TexkomData* data = texkom_alloc();

    // What Add Manually generates has to be a frame the load path would accept, because the user
    // saves it and reads it back: FF FF markers, the variant's own type byte, and a checksum that
    // agrees with the UID.
    mu_assert(texkom_make_blank(data, TexkomTypeTk13), "TK13 refused");
    mu_assert_int_eq(TexkomTypeTk13, data->type);
    mu_assert_int_eq(0xFF, data->frame[0]);
    mu_assert_int_eq(0xFF, data->frame[1]);
    mu_assert_int_eq(0x63, data->frame[2]);
    mu_assert(texkom_is_crc_valid(data), "TK13 blank has a bad checksum");

    // TK15 is the same frame as TK13 - the variants differ in timing, not content.
    uint8_t tk13_frame[TEXKOM_TEST_FRAME_SIZE];
    memcpy(tk13_frame, data->frame, TEXKOM_TEST_FRAME_SIZE);
    mu_assert(texkom_make_blank(data, TexkomTypeTk15), "TK15 refused");
    mu_assert(memcmp(tk13_frame, data->frame, TEXKOM_TEST_FRAME_SIZE) == 0, "TK15 differs");

    mu_assert(texkom_make_blank(data, TexkomTypeTk17), "TK17 refused");
    mu_assert_int_eq(0xCA, data->frame[2]);
    mu_assert(texkom_is_crc_valid(data), "TK17 blank has a bad checksum");

    // MMBIT spends frame[3] on a second marker, which the load path checks for.
    mu_assert(texkom_make_blank(data, TexkomTypeMmbit), "MMBIT refused");
    mu_assert_int_eq(0xFF, data->frame[2]);
    mu_assert_int_eq(0xFF, data->frame[3]);
    mu_assert(texkom_is_crc_valid(data), "MMBIT blank has a bad checksum");

    // A blank still has to take a UID of the variant's own length and stay consistent.
    const uint8_t uid[] = {0xAA, 0xBB, 0xCC};
    mu_assert(texkom_set_uid(data, uid, TEXKOM_MMBIT_UID_SIZE), "MMBIT blank refused a UID");
    mu_assert(texkom_is_crc_valid(data), "UID on a blank left a bad checksum");

    // Unknown names no variant, so there is nothing to lay down.
    mu_assert(!texkom_make_blank(data, TexkomTypeUnknown), "Unknown accepted");
    mu_assert(!texkom_make_blank(data, TexkomTypeNum), "Out-of-range type accepted");

    texkom_free(data);
}

MU_TEST(texkom_uid_accessors) {
    TexkomData* data = texkom_alloc();
    size_t uid_len = 0;

    // Every variant but MMBIT keeps a 4-byte UID at offset 3.
    data->type = TexkomTypeTk13;
    memcpy(data->frame, texkom_test_tk13_frame, TEXKOM_TEST_FRAME_SIZE);
    const uint8_t* uid = texkom_get_uid(data, &uid_len);
    mu_assert_int_eq(TEXKOM_UID_SIZE, uid_len);
    mu_assert(uid == &data->frame[TEXKOM_UID_OFFSET], "TK13 UID is not at offset 3");

    // Setting a UID of the right length has to leave the checksum consistent, which is what the
    // Edit UID screen relies on.
    const uint8_t replacement[] = {0x11, 0x22, 0x33, 0x44};
    mu_assert(texkom_set_uid(data, replacement, sizeof(replacement)), "TK13 set_uid refused");
    mu_assert(memcmp(&data->frame[TEXKOM_UID_OFFSET], replacement, 4) == 0, "UID not stored");
    mu_assert(texkom_is_crc_valid(data), "set_uid left a bad checksum");

    // A length the variant does not use is refused rather than written somewhere else.
    mu_assert(!texkom_set_uid(data, replacement, 3), "TK13 accepted a 3-byte UID");
    mu_assert(!texkom_set_uid(data, replacement, 0), "TK13 accepted an empty UID");

    // MMBIT keeps 3 bytes at offset 4, and its low checksum nibble is payload.
    data->type = TexkomTypeMmbit;
    uid = texkom_get_uid(data, &uid_len);
    mu_assert_int_eq(TEXKOM_MMBIT_UID_SIZE, uid_len);
    mu_assert(uid == &data->frame[TEXKOM_MMBIT_UID_OFFSET], "MMBIT UID is not at offset 4");

    data->frame[7] = 0x0A;
    mu_assert(texkom_set_uid(data, replacement, TEXKOM_MMBIT_UID_SIZE), "MMBIT set_uid refused");
    mu_assert_int_eq(0x0A, data->frame[7] & 0x0F);
    mu_assert(texkom_is_crc_valid(data), "MMBIT set_uid left a bad checksum");
    mu_assert(!texkom_set_uid(data, replacement, 4), "MMBIT accepted a 4-byte UID");

    texkom_free(data);
}

static void texkom_file_test(TexkomType type, const uint8_t* frame) {
    NfcDevice* nfc_device = nfc_device_alloc();
    TexkomData* data = texkom_alloc();

    data->type = type;
    memcpy(data->frame, frame, TEXKOM_TEST_FRAME_SIZE);

    nfc_device_set_data(nfc_device, NfcProtocolTexkom, data);
    nfc_test_save_and_load(nfc_device);

    texkom_free(data);
    nfc_device_free(nfc_device);
}

MU_TEST(texkom_file_tests) {
    // MMBIT is the interesting one: its 3-byte UID is the shortest any protocol writes to the
    // shared Uid key, and the loader sets the UID before the frame, when the type is not yet
    // known.
    const uint8_t mmbit[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x12, 0x34, 0x56, 0x80};

    texkom_file_test(TexkomTypeTk13, texkom_test_tk13_frame);
    texkom_file_test(TexkomTypeTk15, texkom_test_tk13_frame);
    texkom_file_test(TexkomTypeTk17, texkom_test_tk17_frame);
    texkom_file_test(TexkomTypeMmbit, mmbit);
}

MU_TEST_SUITE(nfc) {
    nfc_test_alloc();

    MU_RUN_TEST(iso14443_3a_reader);
    MU_RUN_TEST(iso14443_3a_sak_cl1_reader);
    MU_RUN_TEST(mf_ultralight_11_reader);
    MU_RUN_TEST(mf_ultralight_21_reader);
    MU_RUN_TEST(ntag_215_reader);
    MU_RUN_TEST(ntag_216_reader);
    MU_RUN_TEST(ntag_213_locked_reader);
    MU_RUN_TEST(mf_ultralight_c_reader);

    MU_RUN_TEST(mf_ultralight_write);

    MU_RUN_TEST(iso14443_3a_4b_file_test);
    MU_RUN_TEST(iso14443_3a_7b_file_test);
    MU_RUN_TEST(iso14443_3a_sak_cl1_file_test);
    MU_RUN_TEST(iso14443_3a_sak_cl1_load_test);
    MU_RUN_TEST(mf_desfire_sak_cl1_default_test);

    MU_RUN_TEST(mf_ultralight_file_test);
    MU_RUN_TEST(mf_ultralight_ev1_11_file_test);
    MU_RUN_TEST(mf_ultralight_ev1_h11_file_test);
    MU_RUN_TEST(mf_ultralight_ev1_21_file_test);
    MU_RUN_TEST(mf_ultralight_ev1_h21_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_203_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_213_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_215_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_216_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_i2c_1k_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_i2c_2k_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_i2c_plus_1k_file_test);
    MU_RUN_TEST(mf_ultralight_ntag_i2c_plus_2k_file_test);

    MU_RUN_TEST(mf_classic_mini_file_test);
    MU_RUN_TEST(mf_classic_1k_4b_file_test);
    MU_RUN_TEST(mf_classic_1k_7b_file_test);
    MU_RUN_TEST(mf_classic_4k_4b_file_test);
    MU_RUN_TEST(mf_classic_4k_7b_file_test);

    MU_RUN_TEST(mf_classic_reader);
    MU_RUN_TEST(mf_classic_write);
    MU_RUN_TEST(mf_classic_value_block);
    MU_RUN_TEST(mf_classic_send_frame_test);
    MU_RUN_TEST(mf_classic_nonce_mode_hard_test);
    MU_RUN_TEST(mf_classic_nonce_mode_weak_test);
    // After Weak, so a mode leaking into a new listener would show
    MU_RUN_TEST(mf_classic_nonce_mode_default_test);
    MU_RUN_TEST(mf_classic_nonce_mode_static_test);
    MU_RUN_TEST(mf_classic_nonce_mode_static_encrypted_test);
    MU_RUN_TEST(mf_classic_nonce_static_enc_paper_test);
    MU_RUN_TEST(mf_classic_dict_test);
    MU_RUN_TEST(felica_read);
    MU_RUN_TEST(felica_read_auth);
    MU_RUN_TEST(felica_standard_file_test);
    MU_RUN_TEST(felica_standard_v2_file_test);
    MU_RUN_TEST(felica_standard_v3_file_test);
    MU_RUN_TEST(felica_oversized_lite_file_test);
    MU_RUN_TEST(felica_standard_read);

    MU_RUN_TEST(slix_file_with_capabilities_test);
    MU_RUN_TEST(slix_set_password_default_cap_correct_pass);
    MU_RUN_TEST(slix_set_password_default_cap_incorrect_pass);
    MU_RUN_TEST(slix_set_password_access_all_passwords_cap);

    MU_RUN_TEST(mf_plus_crypto_cmac_rfc4493);
    MU_RUN_TEST(mf_plus_crypto_data_iv_layout);

    MU_RUN_TEST(mf_ultralight_3des_key_swap_order_test);
    MU_RUN_TEST(texkom_decode_tk13);
    MU_RUN_TEST(texkom_decode_tk15);
    MU_RUN_TEST(texkom_decode_tk17);
    MU_RUN_TEST(texkom_decode_mmbit);
    MU_RUN_TEST(texkom_decode_rejects_junk);
    MU_RUN_TEST(texkom_crc_reference_values);
    MU_RUN_TEST(texkom_expected_crc);
    MU_RUN_TEST(texkom_make_blank_frames);
    MU_RUN_TEST(texkom_uid_accessors);
    MU_RUN_TEST(texkom_file_tests);

    nfc_test_free();
}

int run_minunit_test_nfc(void) {
    MU_RUN_SUITE(nfc);
    return MU_EXIT_CODE;
}

TEST_API_DEFINE(run_minunit_test_nfc)
