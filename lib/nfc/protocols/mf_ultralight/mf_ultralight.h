#pragma once

#include <lib/nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <mbedtls/include/mbedtls/des.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MF_ULTRALIGHT_TEARING_FLAG_DEFAULT (0xBD)

#define MF_ULTRALIGHT_CMD_GET_VERSION   (0x60)
#define MF_ULTRALIGHT_CMD_READ_PAGE     (0x30)
#define MF_ULTRALIGHT_CMD_FAST_READ     (0x3A)
#define MF_ULTRALIGHT_CMD_SECTOR_SELECT (0xC2)
#define MF_ULTRALIGHT_CMD_COMP_WRITE    (0xA0)
#define MF_ULTRALIGHT_CMD_WRITE_PAGE    (0xA2)
#define MF_ULTRALIGHT_CMD_FAST_WRITE    (0xA6)
#define MF_ULTRALIGHT_CMD_READ_SIG      (0x3C)
#define MF_ULTRALIGHT_CMD_READ_CNT      (0x39)
#define MF_ULTRALIGHT_CMD_INCR_CNT      (0xA5)
#define MF_ULTRALIGHT_CMD_CHECK_TEARING (0x3E)
#define MF_ULTRALIGHT_CMD_PWD_AUTH      (0x1B)
#define MF_ULTRALIGHT_CMD_AUTH          (0x1A)
#define MF_ULTRALIGHT_CMD_VCSL          (0x4B)

#define MF_ULTRALIGHT_CMD_ACK      (0x0A)
#define MF_ULTRALIGHT_CMD_NACK     (0x00)
#define MF_ULTRALIGHT_CMD_AUTH_NAK (0x04)

#define MF_ULTRALIGHT_MAX_CNTR_VAL       (0x00FFFFFF)
#define MF_ULTRALIGHT_MAX_PAGE_NUM       (510)
#define MF_ULTRALIGHT_PAGE_SIZE          (4U)
#define MF_ULTRALIGHT_SIGNATURE_SIZE     (32)
#define MF_ULTRALIGHT_AES_SIGNATURE_SIZE (48) // secp192r1, MF0AES20 only
#define MF_ULTRALIGHT_COUNTER_SIZE       (3)
#define MF_ULTRALIGHT_COUNTER_NUM        (3)
#define MF_ULTRALIGHT_TEARING_FLAG_SIZE  (1)
#define MF_ULTRALIGHT_TEARING_FLAG_NUM   (3)
#define MF_ULTRALIGHT_AUTH_PASSWORD_SIZE (4)
#define MF_ULTRALIGHT_AUTH_PACK_SIZE     (2)

#define MF_ULTRALIGHT_C_AUTH_RESPONSE_SIZE      (9)
#define MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE       (16)
#define MF_ULTRALIGHT_C_AUTH_DATA_SIZE          (MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE)
#define MF_ULTRALIGHT_C_AUTH_IV_BLOCK_SIZE      (8)
#define MF_ULTRALIGHT_C_AUTH_RND_BLOCK_SIZE     (8)
#define MF_ULTRALIGHT_C_AUTH_RND_A_BLOCK_OFFSET (0)
#define MF_ULTRALIGHT_C_AUTH_RND_B_BLOCK_OFFSET (8)
#define MF_ULTRALIGHT_C_ENCRYPTED_PACK_SIZE     (MF_ULTRALIGHT_C_AUTH_DATA_SIZE + 1)

// MIFARE Ultralight AES (MF0AES20): AES-128, 3-pass mutual auth (CBC, zero IV) sharing the
// AUTHENTICATE (0x1A / 0xAF) command bytes with Ultralight-C; the algorithm is disambiguated by
// MfUltralightType. 144-byte user memory, 60 pages (0x00-0x3B).
#define MF_ULTRALIGHT_AES_KEY_SIZE          (16)
#define MF_ULTRALIGHT_AES_BLOCK_SIZE        (16)
// Secure-messaging (CMAC) message MAC: the 8 odd-indexed bytes of the full AES-CMAC.
#define MF_ULTRALIGHT_AES_CMAC_SIZE         (8)
// AUTHENTICATE part 1 response: 0xAF + ek(RndB)
#define MF_ULTRALIGHT_AES_AUTH_P1_RESP_SIZE (1 + MF_ULTRALIGHT_AES_BLOCK_SIZE)
// AUTHENTICATE part 2 command: 0xAF + ek(RndA || RndB')
#define MF_ULTRALIGHT_AES_AUTH_P2_CMD_SIZE  (1 + 2 * MF_ULTRALIGHT_AES_BLOCK_SIZE)
// AUTHENTICATE part 2 response: 0x00 + ek(RndA')
#define MF_ULTRALIGHT_AES_AUTH_P2_RESP_SIZE (1 + MF_ULTRALIGHT_AES_BLOCK_SIZE)
// DataProtKey lives at pages 0x30-0x33. Key pages always read back as zero, so a recovered key is
// stashed here in card byte order (reversed key value, memory[i] = key[15-i]; see
// mf_ultralight_aes_get_key) for display/save. Unlike UL-C's 3DES key, which is kept natural.
#define MF_ULTRALIGHT_AES_DATA_KEY_PAGE     (0x30)

// UL-AES configuration page layout (datasheet Tables 7-15). CFG page 0x29: RID_ACT/SEC_MSG_ACT in
// byte 0, AUTH0 in byte 3. ACCESS page 0x2A: the access byte 0 (bits below), VCTID in byte 1,
// AUTH_LIM in bytes 2-3. LOCK_KEYS page 0x2D byte 0: per-key lock bits.
#define MF_ULTRALIGHT_AES_CFG_PAGE          (0x29)
#define MF_ULTRALIGHT_AES_ACCESS_PAGE       (0x2A)
#define MF_ULTRALIGHT_AES_LOCK_KEYS_PAGE    (0x2D)
#define MF_ULTRALIGHT_AES_CFG_RID_ACT       (1U << 0) // page 0x29 byte 0
#define MF_ULTRALIGHT_AES_CFG_SEC_MSG_ACT   (1U << 1) // page 0x29 byte 0
#define MF_ULTRALIGHT_AES_ACCESS_CNT_RD_EN  (1U << 2) // page 0x2A byte 0
#define MF_ULTRALIGHT_AES_ACCESS_CNT_INC_EN (1U << 3) // page 0x2A byte 0
#define MF_ULTRALIGHT_AES_ACCESS_CFGLCK     (1U << 6) // page 0x2A byte 0 (LOCK_USER_CFG)
#define MF_ULTRALIGHT_AES_ACCESS_PROT       (1U << 7) // page 0x2A byte 0
#define MF_ULTRALIGHT_AES_LOCK_KEY0         (1U << 6) // page 0x2D byte 0 (LOCK_AES_KEY0)
#define MF_ULTRALIGHT_AES_LOCK_KEY1         (1U << 7) // page 0x2D byte 0 (LOCK_AES_KEY1)

// UL-C (MF0ICU2) configuration layout, the 3DES counterpart to the UL-AES block above. The 3DES
// key occupies four pages which always read back as zero; a READ of the first config page
// returns the whole block, hence the byte offsets into it.
#define MF_ULTRALIGHT_C_KEY_PAGE_FIRST   (0x2C) // 44
#define MF_ULTRALIGHT_C_KEY_PAGE_LAST    (0x2F) // 47
#define MF_ULTRALIGHT_C_CFG_FIRST_PAGE   (0x28)
#define MF_ULTRALIGHT_C_CFG_LOCK_OFFSET  (1) // page 0x28 byte 1 (Lock Byte 3)
#define MF_ULTRALIGHT_C_CFG_LOCK_KEY     (1U << 7) // page 0x28 byte 1, locks the key pages
#define MF_ULTRALIGHT_C_CFG_AUTH0_OFFSET (8) // page 0x2A byte 0

typedef enum {
    MfUltralightErrorNone,
    MfUltralightErrorNotPresent,
    MfUltralightErrorProtocol,
    MfUltralightErrorAuth,
    MfUltralightErrorTimeout,
} MfUltralightError;

typedef enum {
    MfUltralightTypeOrigin,
    MfUltralightTypeNTAG203,
    MfUltralightTypeMfulC,
    MfUltralightTypeUL11,
    MfUltralightTypeUL21,
    MfUltralightTypeNTAG213,
    MfUltralightTypeNTAG215,
    MfUltralightTypeNTAG216,
    MfUltralightTypeNTAGI2C1K,
    MfUltralightTypeNTAGI2C2K,
    MfUltralightTypeNTAGI2CPlus1K,
    MfUltralightTypeNTAGI2CPlus2K,
    MfUltralightTypeNTAG210,
    MfUltralightTypeNTAG212,
    MfUltralightTypeUltralightAES,
    // GetVersion succeeded but the IC is not one we model; distinct from Origin, which means
    // "no GetVersion -> original Ultralight".
    MfUltralightTypeUnknown,

    MfUltralightTypeNum,
} MfUltralightType;

typedef enum {
    MfUltralightFeatureSupportReadVersion = (1U << 0),
    MfUltralightFeatureSupportReadSignature = (1U << 1),
    MfUltralightFeatureSupportReadCounter = (1U << 2),
    MfUltralightFeatureSupportCheckTearingFlag = (1U << 3),
    MfUltralightFeatureSupportFastRead = (1U << 4),
    MfUltralightFeatureSupportIncCounter = (1U << 5),
    MfUltralightFeatureSupportFastWrite = (1U << 6),
    MfUltralightFeatureSupportCompatibleWrite = (1U << 7),
    MfUltralightFeatureSupportPasswordAuth = (1U << 8),
    MfUltralightFeatureSupportVcsl = (1U << 9),
    MfUltralightFeatureSupportSectorSelect = (1U << 10),
    MfUltralightFeatureSupportSingleCounter = (1U << 11),
    MfUltralightFeatureSupportAsciiMirror = (1U << 12),
    MfUltralightFeatureSupportCounterInMemory = (1U << 13),
    MfUltralightFeatureSupportDynamicLock = (1U << 14),
    MfUltralightFeatureSupportAuthenticate = (1U << 15),
} MfUltralightFeatureSupport;

typedef struct {
    uint8_t data[MF_ULTRALIGHT_PAGE_SIZE];
} MfUltralightPage;

typedef struct {
    MfUltralightPage page[4];
} MfUltralightPageReadCommandData;

typedef struct {
    uint8_t header;
    uint8_t vendor_id;
    uint8_t prod_type;
    uint8_t prod_subtype;
    uint8_t prod_ver_major;
    uint8_t prod_ver_minor;
    uint8_t storage_size;
    uint8_t protocol_type;
} MfUltralightVersion;

typedef struct {
    uint8_t data[MF_ULTRALIGHT_SIGNATURE_SIZE];
} MfUltralightSignature;

typedef union {
    uint32_t counter;
    uint8_t data[MF_ULTRALIGHT_COUNTER_SIZE];
} MfUltralightCounter;

typedef struct {
    uint8_t data;
} MfUltralightTearingFlag;

typedef struct {
    uint8_t data[MF_ULTRALIGHT_AUTH_PASSWORD_SIZE];
} MfUltralightAuthPassword;

typedef struct {
    uint8_t data[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE];
} MfUltralightC3DesAuthKey;

typedef struct {
    uint8_t data[MF_ULTRALIGHT_AES_KEY_SIZE];
} MfUltralightAesKey;

// Argument to AUTHENTICATE part 1 (Arg byte) selecting which stored AES key to authenticate with.
typedef enum {
    MfUltralightAesKeyTypeData = 0x00, // DataProtKey (pages 0x30-0x33)
    MfUltralightAesKeyTypeUid = 0x01, // UIDRetrKey (pages 0x34-0x37)
    MfUltralightAesKeyTypeOriginality = 0x02, // OriginalityKey
} MfUltralightAesKeyType;

typedef struct {
    uint8_t data[MF_ULTRALIGHT_AUTH_PACK_SIZE];
} MfUltralightAuthPack;

typedef enum {
    MfUltralightMirrorNone,
    MfUltralightMirrorUid,
    MfUltralightMirrorCounter,
    MfUltralightMirrorUidCounter,
} MfUltralightMirrorConf;

typedef struct FURI_PACKED {
    union {
        uint8_t value;
        struct {
            uint8_t rfui1                      : 2;
            bool strg_mod_en                   : 1;
            bool rfui2                         : 1;
            uint8_t mirror_byte                : 2;
            MfUltralightMirrorConf mirror_conf : 2;
        };
    } mirror;
    uint8_t rfui1;
    uint8_t mirror_page;
    uint8_t auth0;
    union {
        uint8_t value;
        struct {
            uint8_t authlim       : 3;
            bool nfc_cnt_pwd_prot : 1;
            bool nfc_cnt_en       : 1;
            bool nfc_dis_sec1     : 1; // NTAG I2C Plus only
            bool cfglck           : 1;
            bool prot             : 1;
        };
    } access;
    uint8_t vctid;
    uint8_t rfui2[2];
    MfUltralightAuthPassword password;
    MfUltralightAuthPack pack;
    uint8_t rfui3[2];
} MfUltralightConfigPages;

// Precompiled FAPs reach into this struct directly (page[] above all), and the API minor-version
// bump they are loaded against does not force a rebuild. Everything up to auth_attempts must keep
// the upstream field order so those offsets stay put; new fields go after it, never in the middle.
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
    bool aes_signature_present; // UL-AES 48-byte sig captured (vs the 32-byte `signature` above)
    uint8_t aes_signature[MF_ULTRALIGHT_AES_SIGNATURE_SIZE];
} MfUltralightData;

extern const NfcDeviceBase nfc_device_mf_ultralight;

MfUltralightData* mf_ultralight_alloc(void);

void mf_ultralight_free(MfUltralightData* data);

void mf_ultralight_reset(MfUltralightData* data);

void mf_ultralight_copy(MfUltralightData* data, const MfUltralightData* other);

bool mf_ultralight_verify(MfUltralightData* data, const FuriString* device_type);

bool mf_ultralight_load(MfUltralightData* data, FlipperFormat* ff, uint32_t version);

bool mf_ultralight_save(const MfUltralightData* data, FlipperFormat* ff);

bool mf_ultralight_is_equal(const MfUltralightData* data, const MfUltralightData* other);

const char*
    mf_ultralight_get_device_name(const MfUltralightData* data, NfcDeviceNameType name_type);

const uint8_t* mf_ultralight_get_uid(const MfUltralightData* data, size_t* uid_len);

bool mf_ultralight_set_uid(MfUltralightData* data, const uint8_t* uid, size_t uid_len);

Iso14443_3aData* mf_ultralight_get_base_data(const MfUltralightData* data);

MfUltralightType mf_ultralight_get_type_by_version(MfUltralightVersion* version);

uint16_t mf_ultralight_get_pages_total(MfUltralightType type);

uint32_t mf_ultralight_get_feature_support_set(MfUltralightType type);

uint16_t mf_ultralight_get_config_page_num(MfUltralightType type);

uint8_t mf_ultralight_get_write_end_page(MfUltralightType type);

uint8_t mf_ultralight_get_pwd_page_num(MfUltralightType type);

bool mf_ultralight_is_page_pwd_or_pack(MfUltralightType type, uint16_t page_num);

bool mf_ultralight_support_feature(const uint32_t feature_set, const uint32_t features_to_check);

bool mf_ultralight_get_config_page(const MfUltralightData* data, MfUltralightConfigPages** config);

bool mf_ultralight_is_all_data_read(const MfUltralightData* data);

bool mf_ultralight_is_pwd_pack_read(const MfUltralightData* data);

bool mf_ultralight_detect_protocol(const Iso14443_3aData* iso14443_3a_data);

bool mf_ultralight_is_counter_configured(const MfUltralightData* data);

void mf_ultralight_3des_shift_data(uint8_t* const arr);

bool mf_ultralight_3des_key_valid(const MfUltralightData* data);

const uint8_t* mf_ultralight_3des_get_key(const MfUltralightData* data);

// Read the recovered UL-AES DataProtKey (pages 0x30-0x33) as the actual 16-byte AES key value,
// reversing the card byte order it is stored in. `key` must be MF_ULTRALIGHT_AES_KEY_SIZE bytes.
/**
 * @brief Convert a 2TDEA key between authentication order and the card's page order.
 *
 * Pages 0x2C..0x2F hold each 8-byte half of the key in descending byte order (MF0ICU2 7.5.6), so
 * the bytes that authenticate are not the bytes those pages hold. A key written without this
 * leaves a card that answers every authentication with a NAK and no indication why.
 *
 * Authentication order is what mf_ultralight_3des_get_key() returns, what a saved dump's pages
 * hold, and what the Ultralight-C key dictionary stores. The transform is its own inverse, so
 * this one call converts in both directions.
 *
 * @param[in] in MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE bytes.
 * @param[out] out MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE bytes; may be the same buffer as @p in.
 */
void mf_ultralight_3des_key_swap_order(const uint8_t* in, uint8_t* out);

void mf_ultralight_aes_get_key(const MfUltralightData* data, uint8_t* key);

void mf_ultralight_3des_encrypt(
    mbedtls_des3_context* ctx,
    const uint8_t* ck,
    const uint8_t* iv,
    const uint8_t* input,
    const uint8_t length,
    uint8_t* out);

void mf_ultralight_3des_decrypt(
    mbedtls_des3_context* ctx,
    const uint8_t* ck,
    const uint8_t* iv,
    const uint8_t* input,
    const uint8_t length,
    uint8_t* out);

#ifdef __cplusplus
}
#endif
