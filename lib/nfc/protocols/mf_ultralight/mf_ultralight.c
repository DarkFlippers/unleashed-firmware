#include "mf_ultralight.h"

#include <bit_lib/bit_lib.h>
#include <furi.h>

#define MF_ULTRALIGHT_PROTOCOL_NAME "NTAG/Ultralight"

#define MF_ULTRALIGHT_FORMAT_VERSION_KEY  "Data format version"
#define MF_ULTRALIGHT_TYPE_KEY            MF_ULTRALIGHT_PROTOCOL_NAME " type"
#define MF_ULTRALIGHT_SIGNATURE_KEY       "Signature"
#define MF_ULTRALIGHT_AES_SIGNATURE_KEY   "AES signature"
#define MF_ULTRALIGHT_MIFARE_VERSION_KEY  "Mifare version"
#define MF_ULTRALIGHT_COUNTER_KEY         "Counter"
#define MF_ULTRALIGHT_TEARING_KEY         "Tearing"
#define MF_ULTRALIGHT_PAGES_TOTAL_KEY     "Pages total"
#define MF_ULTRALIGHT_PAGES_READ_KEY      "Pages read"
#define MF_ULTRALIGHT_PAGE_KEY            "Page"
#define MF_ULTRALIGHT_FAILED_ATTEMPTS_KEY "Failed authentication attempts"

typedef struct {
    const char* device_name;
    uint16_t total_pages;
    uint16_t config_page;
    uint32_t feature_set;
} MfUltralightFeatures;

static const uint32_t mf_ultralight_data_format_version = 2;

// Precompiled FAPs (the app catalog builds against upstream headers) index MfUltralightData.page[]
// themselves, so a field inserted ahead of it silently shifts every page a FAP reads - which is how
// the UL-AES signature fields once made every amiibo dump fail its PWD check. Keep additions after
// auth_attempts; the asserts below pin every upstream field to the offset this reference copy of
// the upstream field order gives it, so padding and compiler flags cannot skew the comparison.
typedef struct {
    Iso14443_3aData* iso14443_3a_data;
    MfUltralightType type;
    MfUltralightVersion version;
    MfUltralightSignature signature;
    MfUltralightCounter counter[MF_ULTRALIGHT_COUNTER_NUM];
    MfUltralightTearingFlag tearing_flag[MF_ULTRALIGHT_TEARING_FLAG_NUM];
    MfUltralightPage page[MF_ULTRALIGHT_MAX_PAGE_NUM];
    uint16_t pages_read;
    uint16_t pages_total;
    uint32_t auth_attempts;
} MfUltralightDataUpstreamLayout;

#define MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(field)                                           \
    _Static_assert(                                                                           \
        offsetof(MfUltralightData, field) == offsetof(MfUltralightDataUpstreamLayout, field), \
        "MfUltralightData." #field " moved: breaks precompiled FAPs")

MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(counter);
MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(tearing_flag);
MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(page);
MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(pages_read);
MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(pages_total);
MF_ULTRALIGHT_ASSERT_UPSTREAM_OFFSET(auth_attempts);
_Static_assert(
    offsetof(MfUltralightData, aes_signature_present) > offsetof(MfUltralightData, auth_attempts),
    "Unleashed-only MfUltralightData fields must stay after auth_attempts");

static const MfUltralightFeatures mf_ultralight_features[MfUltralightTypeNum] = {
    [MfUltralightTypeOrigin] =
        {
            .device_name = "Mifare Ultralight",
            .total_pages = 16,
            .config_page = 0,
            .feature_set = MfUltralightFeatureSupportCompatibleWrite,
        },
    [MfUltralightTypeMfulC] =
        {
            .device_name = "Mifare Ultralight C",
            .total_pages = 48,
            .config_page = 0,
            .feature_set = MfUltralightFeatureSupportCompatibleWrite |
                           MfUltralightFeatureSupportAuthenticate,
        },
    [MfUltralightTypeNTAG203] =
        {
            .device_name = "NTAG203",
            .total_pages = 42,
            .config_page = 0,
            .feature_set = MfUltralightFeatureSupportCompatibleWrite |
                           MfUltralightFeatureSupportCounterInMemory,
        },
    [MfUltralightTypeUL11] =
        {
            .device_name = "Mifare Ultralight 11",
            .total_pages = 20,
            .config_page = 16,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportReadCounter |
                MfUltralightFeatureSupportCheckTearingFlag | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportIncCounter | MfUltralightFeatureSupportCompatibleWrite |
                MfUltralightFeatureSupportPasswordAuth | MfUltralightFeatureSupportVcsl,
        },
    [MfUltralightTypeUL21] =
        {
            .device_name = "Mifare Ultralight 21",
            .total_pages = 41,
            .config_page = 37,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportReadCounter |
                MfUltralightFeatureSupportCheckTearingFlag | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportIncCounter | MfUltralightFeatureSupportCompatibleWrite |
                MfUltralightFeatureSupportPasswordAuth | MfUltralightFeatureSupportVcsl |
                MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAG213] =
        {
            .device_name = "NTAG213",
            .total_pages = 45,
            .config_page = 41,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportReadCounter | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportCompatibleWrite |
                MfUltralightFeatureSupportPasswordAuth | MfUltralightFeatureSupportSingleCounter |
                MfUltralightFeatureSupportAsciiMirror | MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAG215] =
        {
            .device_name = "NTAG215",
            .total_pages = 135,
            .config_page = 131,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportReadCounter | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportCompatibleWrite |
                MfUltralightFeatureSupportPasswordAuth | MfUltralightFeatureSupportSingleCounter |
                MfUltralightFeatureSupportAsciiMirror | MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAG216] =
        {
            .device_name = "NTAG216",
            .total_pages = 231,
            .config_page = 227,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportReadCounter | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportCompatibleWrite |
                MfUltralightFeatureSupportPasswordAuth | MfUltralightFeatureSupportSingleCounter |
                MfUltralightFeatureSupportAsciiMirror | MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAGI2C1K] =
        {
            .device_name = "NTAG I2C 1K",
            .total_pages = 231,
            .config_page = 0,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportSectorSelect | MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAGI2C2K] =
        {
            .device_name = "NTAG I2C 2K",
            .total_pages = 485,
            .config_page = 0,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportFastRead |
                MfUltralightFeatureSupportSectorSelect | MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAGI2CPlus1K] =
        {
            .device_name = "NTAG I2C Plus 1K",
            .total_pages = 236,
            .config_page = 227,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportFastRead | MfUltralightFeatureSupportPasswordAuth |
                MfUltralightFeatureSupportSectorSelect | MfUltralightFeatureSupportFastWrite |
                MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAGI2CPlus2K] =
        {
            .device_name = "NTAG I2C Plus 2K",
            .total_pages = 492,
            .config_page = 227,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportFastRead | MfUltralightFeatureSupportPasswordAuth |
                MfUltralightFeatureSupportSectorSelect | MfUltralightFeatureSupportFastWrite |
                MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeNTAG210] =
        {
            // Same layout as MF0UL11 (20 pages, config 16) but NTAG (no EV1 counters); read-only.
            .device_name = "NTAG210",
            .total_pages = 20,
            .config_page = 16,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportFastRead | MfUltralightFeatureSupportPasswordAuth |
                MfUltralightFeatureSupportCompatibleWrite,
        },
    [MfUltralightTypeNTAG212] =
        {
            // Same memory layout as MF0UL21 (128-byte, 41 pages, config at 37, dynamic lock).
            .device_name = "NTAG212",
            .total_pages = 41,
            .config_page = 37,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportReadSignature |
                MfUltralightFeatureSupportFastRead | MfUltralightFeatureSupportPasswordAuth |
                MfUltralightFeatureSupportCompatibleWrite | MfUltralightFeatureSupportDynamicLock,
        },
    [MfUltralightTypeUltralightAES] =
        {
            // 144-byte user memory, 60 pages (0x00-0x3B). AES 3-pass auth = the Authenticate feature
            // (shared with UL-C, branched on type). Three 24-bit one-way counters (ReadCounter /
            // IncCounter), no tearing-flag command. No ReadSignature feature flag (the 48-byte
            // secp192r1 sig doesn't fit the shared 32-byte struct - it's read/served via a type-branch
            // instead) and no FastRead (plain READ suffices); config_page = 0 as the UL-AES config
            // layout isn't modeled.
            .device_name = "Mifare Ultralight AES",
            .total_pages = 60,
            .config_page = 0,
            .feature_set =
                MfUltralightFeatureSupportReadVersion | MfUltralightFeatureSupportAuthenticate |
                MfUltralightFeatureSupportReadCounter | MfUltralightFeatureSupportIncCounter,
        },
    [MfUltralightTypeUnknown] =
        {
            // Unmodelled IC: conservative 16-page read, no Write (omitted from the app allow-list).
            .device_name = "NTAG/Ultralight (Unknown)",
            .total_pages = 16,
            .config_page = 0,
            .feature_set = MfUltralightFeatureSupportCompatibleWrite,
        },
};

const NfcDeviceBase nfc_device_mf_ultralight = {
    .protocol_name = MF_ULTRALIGHT_PROTOCOL_NAME,
    .alloc = (NfcDeviceAlloc)mf_ultralight_alloc,
    .free = (NfcDeviceFree)mf_ultralight_free,
    .reset = (NfcDeviceReset)mf_ultralight_reset,
    .copy = (NfcDeviceCopy)mf_ultralight_copy,
    .verify = (NfcDeviceVerify)mf_ultralight_verify,
    .load = (NfcDeviceLoad)mf_ultralight_load,
    .save = (NfcDeviceSave)mf_ultralight_save,
    .is_equal = (NfcDeviceEqual)mf_ultralight_is_equal,
    .get_name = (NfcDeviceGetName)mf_ultralight_get_device_name,
    .get_uid = (NfcDeviceGetUid)mf_ultralight_get_uid,
    .set_uid = (NfcDeviceSetUid)mf_ultralight_set_uid,
    .get_base_data = (NfcDeviceGetBaseData)mf_ultralight_get_base_data,
};

MfUltralightData* mf_ultralight_alloc(void) {
    MfUltralightData* data = malloc(sizeof(MfUltralightData));
    data->iso14443_3a_data = iso14443_3a_alloc();
    return data;
}

void mf_ultralight_free(MfUltralightData* data) {
    furi_check(data);

    iso14443_3a_free(data->iso14443_3a_data);
    free(data);
}

void mf_ultralight_reset(MfUltralightData* data) {
    furi_check(data);

    iso14443_3a_reset(data->iso14443_3a_data);
    data->aes_signature_present = false;
    memset(data->aes_signature, 0, sizeof(data->aes_signature));
}

void mf_ultralight_copy(MfUltralightData* data, const MfUltralightData* other) {
    furi_check(data);
    furi_check(other);

    iso14443_3a_copy(data->iso14443_3a_data, other->iso14443_3a_data);
    for(size_t i = 0; i < COUNT_OF(data->counter); i++) {
        data->counter[i] = other->counter[i];
    }
    for(size_t i = 0; i < COUNT_OF(data->tearing_flag); i++) {
        data->tearing_flag[i] = other->tearing_flag[i];
    }
    for(size_t i = 0; i < COUNT_OF(data->page); i++) {
        data->page[i] = other->page[i];
    }

    data->type = other->type;
    data->version = other->version;
    data->signature = other->signature;
    data->aes_signature_present = other->aes_signature_present;
    memcpy(data->aes_signature, other->aes_signature, sizeof(data->aes_signature));

    data->pages_read = other->pages_read;
    data->pages_total = other->pages_total;
    data->auth_attempts = other->auth_attempts;
}

static const char*
    mf_ultralight_get_device_name_by_type(MfUltralightType type, NfcDeviceNameType name_type) {
    if(name_type == NfcDeviceNameTypeShort &&
       (type == MfUltralightTypeUL11 || type == MfUltralightTypeUL21)) {
        type = MfUltralightTypeOrigin;
    }

    return mf_ultralight_features[type].device_name;
}

bool mf_ultralight_verify(MfUltralightData* data, const FuriString* device_type) {
    furi_check(data);
    furi_check(device_type);

    bool verified = false;

    for(MfUltralightType i = 0; i < MfUltralightTypeNum; i++) {
        const char* name = mf_ultralight_get_device_name_by_type(i, NfcDeviceNameTypeFull);
        verified = furi_string_equal(device_type, name);
        if(verified) {
            data->type = i;
            break;
        }
    }

    return verified;
}

bool mf_ultralight_load(MfUltralightData* data, FlipperFormat* ff, uint32_t version) {
    furi_check(data);
    furi_check(ff);

    FuriString* temp_str = furi_string_alloc();
    bool parsed = false;

    do {
        // Read ISO14443_3A data
        if(!iso14443_3a_load(data->iso14443_3a_data, ff, version)) break;

        // Read Ultralight specific data
        // Read Mifare Ultralight format version
        uint32_t data_format_version = 0;
        if(!flipper_format_read_uint32(
               ff, MF_ULTRALIGHT_FORMAT_VERSION_KEY, &data_format_version, 1)) {
            if(!flipper_format_rewind(ff)) break;
        }

        // Read Mifare Ultralight type
        if(data_format_version > 1) {
            if(!flipper_format_read_string(ff, MF_ULTRALIGHT_TYPE_KEY, temp_str)) break;
            if(!mf_ultralight_verify(data, temp_str)) break;
        }

        // Read signature
        if(!flipper_format_read_hex(
               ff,
               MF_ULTRALIGHT_SIGNATURE_KEY,
               data->signature.data,
               sizeof(MfUltralightSignature)))
            break;
        // Read Mifare version
        if(!flipper_format_read_hex(
               ff,
               MF_ULTRALIGHT_MIFARE_VERSION_KEY,
               (uint8_t*)&data->version,
               sizeof(MfUltralightVersion)))
            break;
        // Read counters and tearing flags
        bool counters_parsed = true;
        for(size_t i = 0; i < 3; i++) {
            furi_string_printf(temp_str, "%s %d", MF_ULTRALIGHT_COUNTER_KEY, i);
            if(!flipper_format_read_uint32(
                   ff, furi_string_get_cstr(temp_str), &data->counter[i].counter, 1)) {
                counters_parsed = false;
                break;
            }
            furi_string_printf(temp_str, "%s %d", MF_ULTRALIGHT_TEARING_KEY, i);
            if(!flipper_format_read_hex(
                   ff, furi_string_get_cstr(temp_str), &data->tearing_flag[i].data, 1)) {
                counters_parsed = false;
                break;
            }
        }
        if(!counters_parsed) break;
        // Read pages
        uint32_t pages_total = 0;
        if(!flipper_format_read_uint32(ff, MF_ULTRALIGHT_PAGES_TOTAL_KEY, &pages_total, 1)) break;
        uint32_t pages_read = 0;
        if(data_format_version < mf_ultralight_data_format_version) { //-V547
            pages_read = pages_total;
        } else {
            if(!flipper_format_read_uint32(ff, MF_ULTRALIGHT_PAGES_READ_KEY, &pages_read, 1))
                break;
        }
        data->pages_total = pages_total;
        data->pages_read = pages_read;

        if((pages_read > MF_ULTRALIGHT_MAX_PAGE_NUM) || (pages_total > MF_ULTRALIGHT_MAX_PAGE_NUM))
            break;

        bool pages_parsed = true;
        for(size_t i = 0; i < pages_total; i++) {
            furi_string_printf(temp_str, "%s %d", MF_ULTRALIGHT_PAGE_KEY, i);
            if(!flipper_format_read_hex(
                   ff,
                   furi_string_get_cstr(temp_str),
                   data->page[i].data,
                   sizeof(MfUltralightPage))) {
                pages_parsed = false;
                break;
            }
        }
        if(!pages_parsed) break;

        // Read authentication counter
        if(!flipper_format_read_uint32(
               ff, MF_ULTRALIGHT_FAILED_ATTEMPTS_KEY, &data->auth_attempts, 1)) {
            data->auth_attempts = 0;
        }

        // Optional UL-AES 48-byte originality signature: written only when captured, so its absence
        // (legacy dumps, non-UL-AES cards) simply loads as "no signature".
        data->aes_signature_present = flipper_format_read_hex(
            ff,
            MF_ULTRALIGHT_AES_SIGNATURE_KEY,
            data->aes_signature,
            MF_ULTRALIGHT_AES_SIGNATURE_SIZE);

        parsed = true;
    } while(false);

    furi_string_free(temp_str);

    return parsed;
}

bool mf_ultralight_save(const MfUltralightData* data, FlipperFormat* ff) {
    furi_check(data);
    furi_check(ff);

    FuriString* temp_str = furi_string_alloc();
    bool saved = false;

    do {
        if(!iso14443_3a_save(data->iso14443_3a_data, ff)) break;

        if(!flipper_format_write_comment_cstr(ff, MF_ULTRALIGHT_PROTOCOL_NAME " specific data"))
            break;
        if(!flipper_format_write_uint32(
               ff, MF_ULTRALIGHT_FORMAT_VERSION_KEY, &mf_ultralight_data_format_version, 1))
            break;

        const char* device_type_name =
            mf_ultralight_get_device_name_by_type(data->type, NfcDeviceNameTypeFull);
        if(!flipper_format_write_string_cstr(ff, MF_ULTRALIGHT_TYPE_KEY, device_type_name)) break;
        if(!flipper_format_write_hex(
               ff,
               MF_ULTRALIGHT_SIGNATURE_KEY,
               data->signature.data,
               sizeof(MfUltralightSignature)))
            break;
        if(!flipper_format_write_hex(
               ff,
               MF_ULTRALIGHT_MIFARE_VERSION_KEY,
               (uint8_t*)&data->version,
               sizeof(MfUltralightVersion)))
            break;

        // Write conters and tearing flags data
        bool counters_saved = true;
        for(size_t i = 0; i < 3; i++) {
            furi_string_printf(temp_str, "%s %d", MF_ULTRALIGHT_COUNTER_KEY, i);
            if(!flipper_format_write_uint32(
                   ff, furi_string_get_cstr(temp_str), &data->counter[i].counter, 1)) {
                counters_saved = false;
                break;
            }
            furi_string_printf(temp_str, "%s %d", MF_ULTRALIGHT_TEARING_KEY, i);
            if(!flipper_format_write_hex(
                   ff, furi_string_get_cstr(temp_str), &data->tearing_flag[i].data, 1)) {
                counters_saved = false;
                break;
            }
        }
        if(!counters_saved) break;

        // Write pages data
        uint32_t pages_total = data->pages_total;
        uint32_t pages_read = data->pages_read;
        if(!flipper_format_write_uint32(ff, MF_ULTRALIGHT_PAGES_TOTAL_KEY, &pages_total, 1)) break;
        if(!flipper_format_write_uint32(ff, MF_ULTRALIGHT_PAGES_READ_KEY, &pages_read, 1)) break;
        bool pages_saved = true;
        for(size_t i = 0; i < data->pages_total; i++) {
            furi_string_printf(temp_str, "%s %d", MF_ULTRALIGHT_PAGE_KEY, i);
            if(!flipper_format_write_hex(
                   ff,
                   furi_string_get_cstr(temp_str),
                   data->page[i].data,
                   sizeof(MfUltralightPage))) {
                pages_saved = false;
                break;
            }
        }
        if(!pages_saved) break;

        // Write authentication counter
        if(!flipper_format_write_uint32(
               ff, MF_ULTRALIGHT_FAILED_ATTEMPTS_KEY, &data->auth_attempts, 1))
            break;

        // UL-AES originality sig: emit only when captured (keeps legacy/other-type dumps unchanged).
        if(data->aes_signature_present) {
            if(!flipper_format_write_hex(
                   ff,
                   MF_ULTRALIGHT_AES_SIGNATURE_KEY,
                   data->aes_signature,
                   MF_ULTRALIGHT_AES_SIGNATURE_SIZE))
                break;
        }

        saved = true;
    } while(false);

    furi_string_free(temp_str);

    return saved;
}

bool mf_ultralight_is_equal(const MfUltralightData* data, const MfUltralightData* other) {
    furi_check(data);
    furi_check(other);

    bool is_equal = false;
    bool data_array_is_equal = true;

    do {
        if(!iso14443_3a_is_equal(data->iso14443_3a_data, other->iso14443_3a_data)) break;
        if(data->type != other->type) break;
        if(data->pages_read != other->pages_read) break;
        if(data->pages_total != other->pages_total) break;
        if(data->auth_attempts != other->auth_attempts) break;

        if(memcmp(&data->version, &other->version, sizeof(data->version)) != 0) break;
        if(memcmp(&data->signature, &other->signature, sizeof(data->signature)) != 0) break;
        if(data->aes_signature_present != other->aes_signature_present) break;
        if(memcmp(data->aes_signature, other->aes_signature, sizeof(data->aes_signature)) != 0)
            break;

        for(size_t i = 0; i < COUNT_OF(data->counter); i++) {
            if(memcmp(&data->counter[i], &other->counter[i], sizeof(data->counter[i])) != 0) {
                data_array_is_equal = false;
                break;
            }
        }
        if(!data_array_is_equal) break;

        for(size_t i = 0; i < COUNT_OF(data->tearing_flag); i++) {
            if(memcmp(
                   &data->tearing_flag[i],
                   &other->tearing_flag[i],
                   sizeof(data->tearing_flag[i])) != 0) {
                data_array_is_equal = false;
                break;
            }
        }
        if(!data_array_is_equal) break;

        for(size_t i = 0; i < COUNT_OF(data->page); i++) {
            if(memcmp(&data->page[i], &other->page[i], sizeof(data->page[i])) != 0) {
                data_array_is_equal = false;
                break;
            }
        }
        if(!data_array_is_equal) break;

        is_equal = true;
    } while(false);

    return is_equal;
}

const char*
    mf_ultralight_get_device_name(const MfUltralightData* data, NfcDeviceNameType name_type) {
    furi_check(data);
    furi_check(data->type < MfUltralightTypeNum);

    return mf_ultralight_get_device_name_by_type(data->type, name_type);
}

const uint8_t* mf_ultralight_get_uid(const MfUltralightData* data, size_t* uid_len) {
    furi_check(data);

    return iso14443_3a_get_uid(data->iso14443_3a_data, uid_len);
}

bool mf_ultralight_set_uid(MfUltralightData* data, const uint8_t* uid, size_t uid_len) {
    furi_check(data);

    bool uid_valid = iso14443_3a_set_uid(data->iso14443_3a_data, uid, uid_len);

    if(uid_valid) {
        // Copy UID across first 2 pages
        memcpy(data->page[0].data, data->iso14443_3a_data->uid, 3);
        memcpy(data->page[1].data, &data->iso14443_3a_data->uid[3], 4);

        // Calculate BCC bytes
        data->page[0].data[3] = 0x88 ^ uid[0] ^ uid[1] ^ uid[2];
        data->page[2].data[0] = uid[3] ^ uid[4] ^ uid[5] ^ uid[6];
    }

    return uid_valid;
}

Iso14443_3aData* mf_ultralight_get_base_data(const MfUltralightData* data) {
    furi_check(data);

    return data->iso14443_3a_data;
}

MfUltralightType mf_ultralight_get_type_by_version(MfUltralightVersion* version) {
    furi_check(version);

    // NTAG I2C is matched on subtype/major, NOT the product-type nibble: real silicon reports
    // family 0x07 here while the firmware's own data generator emits 0x04, so the nibble is
    // unreliable for this family. No other modelled IC uses subtype 5 + major 2.
    if(version->prod_subtype == 5 && version->prod_ver_major == 2) {
        if(version->prod_ver_minor == 1) {
            if(version->storage_size == 0x13) return MfUltralightTypeNTAGI2C1K;
            if(version->storage_size == 0x15) return MfUltralightTypeNTAGI2C2K;
        } else if(version->prod_ver_minor == 2) {
            if(version->storage_size == 0x13) return MfUltralightTypeNTAGI2CPlus1K;
            if(version->storage_size == 0x15) return MfUltralightTypeNTAGI2CPlus2K;
        }
        return MfUltralightTypeUnknown;
    }

    // Size from storage_size (lenient, as the legacy logic did). AN10833 names the product family
    // in the low nibble of prod_type; consult it ONLY to split the storage_size values that collide
    // across families (NTAG210/UL11 0x0B, NTAG212/UL21 0x0E, NTAG213/Ultralight AES 0x0F), so a
    // clone with a non-standard prod_type still types by storage as before. Default Unknown not
    // Origin: GetVersion succeeded, so this is never a true original Ultralight.
    const uint8_t family = version->prod_type & 0x0F; // 0x03 = Ultralight, 0x04 = NTAG
    switch(version->storage_size) {
    case 0x00:
    case 0x0B:
        return (family == 0x04) ? MfUltralightTypeNTAG210 : MfUltralightTypeUL11;
    case 0x0E:
        return (family == 0x04) ? MfUltralightTypeNTAG212 : MfUltralightTypeUL21;
    case 0x0F:
        return (family == 0x03) ? MfUltralightTypeUltralightAES : MfUltralightTypeNTAG213;
    case 0x11:
        return MfUltralightTypeNTAG215;
    case 0x13:
        return MfUltralightTypeNTAG216;
    default:
        return MfUltralightTypeUnknown;
    }
}

uint16_t mf_ultralight_get_pages_total(MfUltralightType type) {
    furi_check(type < MfUltralightTypeNum);

    return mf_ultralight_features[type].total_pages;
}

uint32_t mf_ultralight_get_feature_support_set(MfUltralightType type) {
    furi_check(type < MfUltralightTypeNum);

    return mf_ultralight_features[type].feature_set;
}

bool mf_ultralight_detect_protocol(const Iso14443_3aData* iso14443_3a_data) {
    furi_check(iso14443_3a_data);

    // Ultralight/NTAG advertise SAK 0x00 with ATQA high byte 0x00. The ATQA low byte is deliberately
    // NOT checked: it encodes UID size (0x44 for 7-byte, 0x04 for 4-byte), so a 4-byte-UID UL is
    // still UL. Matches PM3 (rejects only atqa[1] != 0x00 || sak != 0x00); non-zero SAK (Classic and
    // its magic clones) is excluded by the SAK term.
    return (iso14443_3a_data->atqa[1] == 0x00) && (iso14443_3a_data->sak == 0x00);
}

uint16_t mf_ultralight_get_config_page_num(MfUltralightType type) {
    furi_check(type < MfUltralightTypeNum);

    return mf_ultralight_features[type].config_page;
}

uint8_t mf_ultralight_get_write_end_page(MfUltralightType type) {
    furi_check(type < MfUltralightTypeNum);
    furi_assert(
        type == MfUltralightTypeUL11 || type == MfUltralightTypeUL21 ||
        type == MfUltralightTypeNTAG213 || type == MfUltralightTypeNTAG215 ||
        type == MfUltralightTypeNTAG216 || type == MfUltralightTypeOrigin ||
        type == MfUltralightTypeMfulC || type == MfUltralightTypeUltralightAES);

    uint8_t end_page = mf_ultralight_get_config_page_num(type);
    if(type == MfUltralightTypeNTAG213 || type == MfUltralightTypeNTAG215 ||
       type == MfUltralightTypeNTAG216) {
        end_page -= 1;
    } else if(type == MfUltralightTypeOrigin || type == MfUltralightTypeMfulC) {
        // ULC: 48 pages total, write pages 4-47 (includes auth config + 3DES key)
        end_page = mf_ultralight_features[type].total_pages;
    } else if(type == MfUltralightTypeUltralightAES) {
        // UL-AES: write only the user data pages 4-0x27 here. The DataProtKey (0x30-0x33) is
        // handled separately (copy-key), and the config/lock pages (0x28-0x2F) are deliberately
        // NOT written to avoid ever locking the target (AUTH0/LOCK_KEYS are one-way).
        end_page = 0x28;
    }

    return end_page;
}

uint8_t mf_ultralight_get_pwd_page_num(MfUltralightType type) {
    furi_check(type < MfUltralightTypeNum);

    uint8_t config_page = mf_ultralight_features[type].config_page;
    return (config_page != 0) ? config_page + 2 : 0;
}

bool mf_ultralight_is_page_pwd_or_pack(MfUltralightType type, uint16_t page) {
    uint8_t pwd_page = mf_ultralight_get_pwd_page_num(type);
    uint8_t pack_page = pwd_page + 1;
    return (pwd_page != 0) && (page == pwd_page || page == pack_page);
}

bool mf_ultralight_support_feature(const uint32_t feature_set, const uint32_t features_to_check) {
    return (feature_set & features_to_check) != 0;
}

bool mf_ultralight_get_config_page(const MfUltralightData* data, MfUltralightConfigPages** config) {
    furi_check(data);
    furi_check(config);

    bool config_pages_found = false;

    uint16_t config_page = mf_ultralight_features[data->type].config_page;
    if(config_page != 0) {
        *config = (MfUltralightConfigPages*)&data->page[config_page]; //-V1027
        config_pages_found = true;
    }

    return config_pages_found;
}

bool mf_ultralight_is_all_data_read(const MfUltralightData* data) {
    furi_check(data);

    bool all_read = false;

    if(data->pages_read == data->pages_total) {
        uint32_t feature_set = mf_ultralight_get_feature_support_set(data->type);
        if(mf_ultralight_support_feature(feature_set, MfUltralightFeatureSupportAuthenticate)) {
            // Auth-capable types (UL-C / UL-AES): reaching pages_total means every page was read
            // (after auth for the protected region, or an unprotected card with AUTH0 disabled).
            all_read = true;
        } else if(!mf_ultralight_support_feature(
                      feature_set, MfUltralightFeatureSupportPasswordAuth)) {
            all_read = true;
        } else {
            // Having read all the pages doesn't mean that we've got everything.
            // By default PWD is 0xFFFFFFFF, but if read back it is always 0x00000000,
            // so a default read on an auth-supported NTAG is never complete.
            MfUltralightConfigPages* config = NULL;
            if(mf_ultralight_get_config_page(data, &config)) {
                uint32_t pass = bit_lib_bytes_to_num_be(
                    config->password.data, sizeof(MfUltralightAuthPassword));
                uint16_t pack =
                    bit_lib_bytes_to_num_be(config->pack.data, sizeof(MfUltralightAuthPack));
                all_read = ((pass != 0) || (pack != 0));
            }
        }
    }

    return all_read;
}

bool mf_ultralight_is_pwd_pack_read(const MfUltralightData* data) {
    furi_check(data);

    // PWD lives at pwd_page, PACK at pwd_page+1. On a read where auth didn't succeed the
    // poller rolls pages_read back by 2 (see try_default_pass) because these pages come back
    // masked as zero, so a contiguous read that still covers both pages means the real values
    // were actually captured. pages_read is persisted, so this holds for loaded dumps too.
    uint8_t pwd_page = mf_ultralight_get_pwd_page_num(data->type);
    return (pwd_page != 0) && (data->pages_read >= pwd_page + 2);
}

bool mf_ultralight_is_counter_configured(const MfUltralightData* data) {
    furi_check(data);

    MfUltralightConfigPages* config = NULL;
    bool configured = false;

    switch(data->type) {
    case MfUltralightTypeNTAG213:
    case MfUltralightTypeNTAG215:
    case MfUltralightTypeNTAG216:
        if(mf_ultralight_get_config_page(data, &config)) {
            configured = config->access.nfc_cnt_en;
        }
        break;

    default:
        configured = true;
        break;
    }

    return configured;
}

void mf_ultralight_3des_shift_data(uint8_t* const data) {
    furi_check(data);

    uint8_t buf = data[0];
    for(uint8_t i = 1; i < MF_ULTRALIGHT_C_AUTH_RND_BLOCK_SIZE; i++) {
        data[i - 1] = data[i];
    }
    data[MF_ULTRALIGHT_C_AUTH_RND_BLOCK_SIZE - 1] = buf;
}

bool mf_ultralight_3des_key_valid(const MfUltralightData* data) {
    furi_check(data);
    furi_check(data->type == MfUltralightTypeMfulC);

    return !(data->pages_read == data->pages_total - 4);
}

const uint8_t* mf_ultralight_3des_get_key(const MfUltralightData* data) {
    furi_check(data);
    furi_check(data->type == MfUltralightTypeMfulC);

    return data->page[44].data;
}

void mf_ultralight_3des_key_swap_order(const uint8_t* in, uint8_t* out) {
    furi_check(in);
    furi_check(out);

    // Through a local copy, so in and out may be the same buffer.
    uint8_t swapped[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE];
    const size_t half = sizeof(swapped) / 2;
    for(size_t i = 0; i < half; i++) {
        swapped[i] = in[half - 1 - i];
        swapped[half + i] = in[sizeof(swapped) - 1 - i];
    }
    memcpy(out, swapped, sizeof(swapped));
}

void mf_ultralight_aes_get_key(const MfUltralightData* data, uint8_t* key) {
    furi_check(data);
    furi_check(key);

    // Key pages 0x30-0x33 hold the DataProtKey in card byte order (memory[i] = key[15-i]); reverse
    // it back to the actual AES key value.
    const uint8_t* stored = data->page[MF_ULTRALIGHT_AES_DATA_KEY_PAGE].data;
    for(size_t i = 0; i < MF_ULTRALIGHT_AES_KEY_SIZE; i++) {
        key[i] = stored[MF_ULTRALIGHT_AES_KEY_SIZE - 1 - i];
    }
}

void mf_ultralight_3des_encrypt(
    mbedtls_des3_context* ctx,
    const uint8_t* ck,
    const uint8_t* iv,
    const uint8_t* input,
    const uint8_t length,
    uint8_t* out) {
    furi_check(ctx);
    furi_check(ck);
    furi_check(iv);
    furi_check(input);
    furi_check(out);

    mbedtls_des3_set2key_enc(ctx, ck);
    mbedtls_des3_crypt_cbc(ctx, MBEDTLS_DES_ENCRYPT, length, (uint8_t*)iv, input, out);
}

void mf_ultralight_3des_decrypt(
    mbedtls_des3_context* ctx,
    const uint8_t* ck,
    const uint8_t* iv,
    const uint8_t* input,
    const uint8_t length,
    uint8_t* out) {
    furi_check(ctx);
    furi_check(ck);
    furi_check(iv);
    furi_check(input);
    furi_check(out);

    mbedtls_des3_set2key_dec(ctx, ck);
    mbedtls_des3_crypt_cbc(ctx, MBEDTLS_DES_DECRYPT, length, (uint8_t*)iv, input, out);
}
