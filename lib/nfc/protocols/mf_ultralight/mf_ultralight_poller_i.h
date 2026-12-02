#pragma once

#include "mf_ultralight_poller.h"
#include <lib/nfc/protocols/iso14443_3a/iso14443_3a_poller_i.h>
#include <lib/bit_lib/bit_lib.h>

#ifdef __cplusplus
extern "C" {
#endif

// Defined in the public mf_ultralight_poller.h so callers driving the poller directly can use
// the same timing; see the note there on why it has to be this long.
#define MF_ULTRALIGHT_MAX_BUFF_SIZE (64)

#define MF_ULTRALIGHT_DEFAULT_PASSWORD (0xffffffffUL)

#define MF_ULTRALIGHT_IS_NTAG_I2C(type)                                                \
    (((type) == MfUltralightTypeNTAGI2C1K) || ((type) == MfUltralightTypeNTAGI2C2K) || \
     ((type) == MfUltralightTypeNTAGI2CPlus1K) || ((type) == MfUltralightTypeNTAGI2CPlus2K))

typedef struct {
    MfUltralightPage page;
    uint8_t page_to_write;
} MfUltralightPollerWritePageCommand;

typedef struct {
    MfUltralightPageReadCommandData data;
    uint8_t start_page;
} MfUltralightPollerReadPageCommand;

typedef struct {
    MfUltralightCounter data;
    uint8_t counter_num;
} MfUltralightPollerReadCounterCommand;

typedef struct {
    MfUltralightTearingFlag data;
    uint8_t tearing_flag_num;
} MfUltralightPollerReadTearingFlagCommand;

typedef union {
    MfUltralightPollerWritePageCommand write_cmd;
    MfUltralightPollerReadPageCommand read_cmd;
    MfUltralightVersion version;
    MfUltralightSignature signature;
    MfUltralightPollerReadCounterCommand counter_cmd;
    MfUltralightPollerReadTearingFlagCommand tearing_flag_cmd;
    MfUltralightData* data;
} MfUltralightPollerContextData;

typedef enum {
    MfUltralightPollerStateIdle,
    MfUltralightPollerStateRequestMode,
    MfUltralightPollerStateReadVersion,
    MfUltralightPollerStateDetectMfulC,
    MfUltralightPollerStateDetectNtag203,
    MfUltralightPollerStateGetFeatureSet,
    MfUltralightPollerStateReadSignature,
    MfUltralightPollerStateReadCounters,
    MfUltralightPollerStateReadTearingFlags,
    MfUltralightPollerStateAuth,
    MfUltralightPollerStateAuthMfulC,
    MfUltralightPollerStateAuthAes,
    MfUltralightPollerStateReadPages,
    MfUltralightPollerStateTryDefaultPass,
    MfUltralightPollerStateCheckMfulCAuthStatus,
    MfUltralightPollerStateReadFailed,
    MfUltralightPollerStateReadSuccess,
    MfUltralightPollerStateRequestWriteData,
    MfUltralightPollerStateWritePages,
    MfUltralightPollerStateWriteFail,
    MfUltralightPollerStateWriteSuccess,

    MfUltralightPollerStateNum,
} MfUltralightPollerState;

// UL-AES secure messaging (CMAC) session, established on auth. `active` is set only after the
// card is found to require CMAC (a plain read or write NAKs right after a successful auth), so a
// normal (plain) card is never affected.
typedef struct {
    uint8_t session_key[MF_ULTRALIGHT_AES_KEY_SIZE];
    uint16_t counter; // CmdCtr, reset to 0 on each auth
    bool active;
} MfUltralightPollerAesCmac;

struct MfUltralightPoller {
    Iso14443_3aPoller* iso14443_3a_poller;
    MfUltralightPollerState state;
    MfUltralightPollerMode mode;
    BitBuffer* tx_buffer;
    BitBuffer* rx_buffer;
    MfUltralightData* data;
    MfUltralightPollerAuthContext auth_context;
    uint32_t feature_set;
    uint16_t pages_read;
    uint16_t pages_total;
    uint8_t counters_read;
    uint8_t counters_total;
    uint8_t tearing_flag_read;
    uint8_t tearing_flag_total;
    uint16_t current_page;
    bool write_skip_key; // If true, skip writing pages 44-47 (3DES key) during ULC write
    const MfUltralightData* write_data; // Saved pointer to source data for write phase
    MfUltralightError error;
    MfUltralightPollerAesCmac aes_cmac; // UL-AES secure-messaging session
    mbedtls_des3_context des_context;

    NfcGenericEvent general_event;
    MfUltralightPollerEvent mfu_event;
    MfUltralightPollerEventData mfu_event_data;
    NfcGenericCallback callback;
    void* context;
};

MfUltralightError mf_ultralight_process_error(Iso14443_3aError error);

MfUltralightPoller* mf_ultralight_poller_alloc(Iso14443_3aPoller* iso14443_3a_poller);

void mf_ultralight_poller_free(MfUltralightPoller* instance);

const MfUltralightData* mf_ultralight_poller_get_data(MfUltralightPoller* instance);

bool mf_ultralight_poller_ntag_i2c_addr_lin_to_tag(
    MfUltralightPoller* instance,
    uint16_t lin_addr,
    uint8_t* sector,
    uint8_t* tag,
    uint8_t* pages_left);

MfUltralightError mf_ultralight_poller_authentication_test(MfUltralightPoller* instance);

// UL-AES 3-pass mutual authentication. On success the PICC is left AUTHENTICATED/TRACEABLE and
// protected pages become readable; the secure-messaging session key + counter are also derived.
// Internal to the poller (only its handlers call it) - not part of the public SDK API.
MfUltralightError mf_ultralight_poller_authenticate_aes(
    MfUltralightPoller* instance,
    const uint8_t* key,
    MfUltralightAesKeyType key_type);

// UL-AES exposes a 48-byte (secp192r1) originality signature via READ_SIG, read unauthenticated
// before the AES auth flow. Best-effort: sets *present and fills `signature` (48 bytes) on success,
// *present = false otherwise (a card without one is not a read failure).
MfUltralightError mf_ultralight_poller_read_signature_aes(
    MfUltralightPoller* instance,
    uint8_t* signature,
    bool* present);

// UL-AES secure-messaging READ: wraps the READ command in a CMAC and verifies the response MAC.
// Requires an established session (see aes_cmac in MfUltralightPoller).
MfUltralightError mf_ultralight_poller_read_page_aes_cmac(
    MfUltralightPoller* instance,
    uint8_t start_page,
    MfUltralightPageReadCommandData* data);

// UL-AES secure-messaging READ_CNT: same MAC framing as the CMAC read, for a 3-byte counter.
MfUltralightError mf_ultralight_poller_read_counter_aes_cmac(
    MfUltralightPoller* instance,
    uint8_t counter_num,
    MfUltralightCounter* data);

// UL-AES secure-messaging WRITE: MAC-wraps the WRITE command; the ACK is a standalone response MAC.
MfUltralightError mf_ultralight_poller_write_page_aes_cmac(
    MfUltralightPoller* instance,
    uint8_t page,
    const MfUltralightPage* data);

#ifdef __cplusplus
}
#endif
