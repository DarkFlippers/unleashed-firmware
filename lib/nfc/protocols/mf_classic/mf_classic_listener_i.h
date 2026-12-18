#pragma once

#include "mf_classic_listener.h"
#include <lib/nfc/protocols/iso14443_3a/iso14443_3a_listener_i.h>
#include <nfc/protocols/nfc_generic_event.h>
#include <nfc/helpers/crypto1.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MfClassicListenerCommandProcessed,
    MfClassicListenerCommandAck,
    MfClassicListenerCommandNack,
    MfClassicListenerCommandSilent,
    MfClassicListenerCommandSleep,
    MfClassicListenerCommandHalt,
} MfClassicListenerCommand;

typedef enum {
    MfClassicListenerStateIdle,
    MfClassicListenerStateAuthComplete,
    // After a 7-bit 0x50, or a REQA with nothing since the select: ATQA the next REQA/WUPA, then
    // go IDLE, not READY (the 0x50 case as RfidResearchGroup/ChameleonUltra#576)
    MfClassicListenerStateProbe,
} MfClassicListenerState;

typedef enum {
    MfClassicListenerCommStatePlain,
    MfClassicListenerCommStateEncrypted,
} MfClassicListenerCommState;

struct MfClassicListener {
    Iso14443_3aListener* iso14443_3a_listener;
    MfClassicListenerState state;
    MfClassicListenerCommState comm_state;
    MfClassicListenerNonceMode nonce_mode; // In comm_state's padding: no field below moves

    MfClassicData* data;
    BitBuffer* tx_plain_buffer;
    BitBuffer* tx_encrypted_buffer;
    BitBuffer* rx_plain_buffer;

    Crypto1* crypto;
    MfClassicAuthContext auth_context;

    // Write block context
    uint8_t write_block;

    // Value operation data
    int32_t transfer_value;
    bool transfer_valid;
    MfClassicValueCommand value_cmd;

    NfcGenericEvent generic_event;
    MfClassicListenerEvent mfc_event;
    MfClassicListenerEventData mfc_event_data;
    NfcGenericCallback callback;
    void* context;

    bool cmd_in_progress;
    size_t current_cmd_idx;
    size_t current_cmd_handler_idx;

    size_t total_block_num;

    // New fields go last: anything added above pushes current_cmd_idx and current_cmd_handler_idx
    // past 124, the reach of a 16-bit Thumb LDR
    uint32_t static_nonce;
    // The LFSR's next nonce, never 0 once a mode is set. Kept across field resets: it does not
    // run with time like a card's, so restarting it would send the same first nonce on every select
    uint32_t prng;
};

#ifdef __cplusplus
}
#endif
