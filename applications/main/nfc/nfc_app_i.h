#pragma once

#include "nfc_app.h"

#include <furi.h>
#include <furi_hal.h>

#include <gui/gui.h>
#include <gui/view.h>
#include <assets_icons.h>
#include <gui/view_dispatcher.h>
#include <gui/scene_manager.h>
#include <notification/notification_messages.h>

#include <gui/modules/submenu.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/dialog_ex.h>
#include <gui/modules/popup.h>
#include <gui/modules/loading.h>
#include <gui/modules/text_input.h>
#include <gui/modules/byte_input.h>
#include <gui/modules/text_box.h>
#include <gui/modules/widget.h>
#include "views/dict_attack.h"
#include "views/detect_reader.h"

#include <nfc/scenes/nfc_scene.h>
#include "helpers/nfc_detected_protocols.h"
#include "helpers/nfc_custom_event.h"
#include "helpers/mf_ultralight_auth.h"
#include "helpers/nfc_key_dict.h"
#include "helpers/mfkey32_logger.h"
#include "helpers/nfc_emv_parser.h"
#include "helpers/mf_classic_key_cache.h"
#include "helpers/mf_plus_key_cache.h"
#include "helpers/protocol_support/nfc_protocol_support.h"
#include "helpers/nfc_supported_cards.h"
#include "helpers/felica_auth.h"
#include "helpers/slix_unlock.h"
#include "helpers/nfc_trace.h"

#include <flipper_application/plugins/composite_resolver.h>
#include <loader/loader.h>
#include <dialogs/dialogs.h>
#include <storage/storage.h>
#include <toolbox/path.h>

#include "rpc/rpc_app.h"

#include <m-array.h>

#include <lib/nfc/nfc.h>
#include <lib/nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <lib/nfc/protocols/iso14443_3a/iso14443_3a_listener.h>
#include <lib/nfc/protocols/mf_ultralight/mf_ultralight_poller.h>
#include <lib/nfc/protocols/mf_ultralight/mf_ultralight_listener.h>

#include <nfc/nfc_poller.h>
#include <nfc/nfc_scanner.h>
#include <nfc/nfc_listener.h>

#include <nfc/nfc_device.h>
#include <nfc/helpers/nfc_data_generator.h>
#include <toolbox/keys_dict.h>

#include <gui/modules/validators.h>
#include <toolbox/path.h>
#include <toolbox/name_generator.h>
#include <dolphin/dolphin.h>

#define NFC_NAME_SIZE             22
#define NFC_TEXT_STORE_SIZE       128
#define NFC_BYTE_INPUT_STORE_SIZE 16
#define NFC_LOG_SIZE_MAX          (1024)
#define NFC_APP_FOLDER            EXT_PATH("nfc")
#define NFC_APP_EXTENSION         ".nfc"
#define NFC_APP_SHADOW_EXTENSION  ".shd"
#define NFC_APP_FILENAME_PREFIX   "NFC"

#define NFC_APP_MFKEY32_LOGS_FILE_NAME ".mfkey32.log"
#define NFC_APP_MFKEY32_LOGS_FILE_PATH (NFC_APP_FOLDER "/" NFC_APP_MFKEY32_LOGS_FILE_NAME)
// What a companion app sends over RPC DataExchange to have the emulation's reader auths saved
// to NFC_APP_MFC_EMULATION_LOG_PATH, in place of the MFKey log
#define NFC_APP_RPC_MFC_EMULATION_LOG  "mfc_emulation_log"
// The same, if sent before LoadFile: each reader auth is also sent back over DataExchange as it
// happens, one or more '\n'-ended lines per message: "Sec <n> key <A|B> ok|nested_failed",
// "Sec <n> key <A|B> failed nt <x> nr <x> ar <x>", and "Dropped <total>" whenever more were dropped
#define NFC_APP_RPC_MFC_EMULATION_LIVE "mfc_emulation_live"
// While not emulating, polls until an ISO 14443-3A card answers and sends back
// "Card uid <hex> atqa <hex> sak <hex>", ATQA MSB first as in a saved file. LoadFile cancels it
#define NFC_APP_RPC_READ_UID           "read_uid"
// The nonce pairs of an emulation NFC_APP_RPC_MFC_EMULATION_LOG asked for, and how its reader
// auths ended per sector key
#define NFC_APP_MFC_EMULATION_LOG_PATH (NFC_APP_FOLDER "/.mfc_emulation.log")

#define NFC_APP_MF_CLASSIC_DICT_USER_PATH (NFC_APP_FOLDER "/assets/mf_classic_dict_user.nfc")
#define NFC_APP_MF_CLASSIC_DICT_USER_NESTED_PATH \
    (NFC_APP_FOLDER "/assets/mf_classic_dict_user_nested.nfc")
#define NFC_APP_MF_CLASSIC_DICT_SYSTEM_PATH (NFC_APP_FOLDER "/assets/mf_classic_dict.nfc")
#define NFC_APP_MF_CLASSIC_DICT_SYSTEM_NESTED_PATH \
    (NFC_APP_FOLDER "/assets/mf_classic_dict_nested.nfc")
#define NFC_APP_MF_ULTRALIGHT_C_DICT_USER_PATH \
    (NFC_APP_FOLDER "/assets/mf_ultralight_c_dict_user.nfc")
#define NFC_APP_MF_ULTRALIGHT_C_DICT_SYSTEM_PATH \
    (NFC_APP_FOLDER "/assets/mf_ultralight_c_dict.nfc")
#define NFC_APP_MF_ULTRALIGHT_AES_DICT_USER_PATH \
    (NFC_APP_FOLDER "/assets/mf_ultralight_aes_dict_user.nfc")
#define NFC_APP_MF_ULTRALIGHT_AES_DICT_SYSTEM_PATH \
    (NFC_APP_FOLDER "/assets/mf_ultralight_aes_dict.nfc")
#define NFC_APP_MF_PLUS_DICT_USER_PATH   (NFC_APP_FOLDER "/assets/mf_plus_dict_user.nfc")
#define NFC_APP_MF_PLUS_DICT_SYSTEM_PATH (NFC_APP_FOLDER "/assets/mf_plus_dict.nfc")

#define NFC_MFKEY32_APP_PATH (EXT_PATH("apps/NFC/mfkey.fap"))

typedef enum {
    NfcRpcStateIdle,
    NfcRpcStateEmulating,
    NfcRpcStateReading,
} NfcRpcState;

typedef struct {
    KeysDict* dict;
    uint8_t sectors_total;
    uint8_t sectors_read;
    uint8_t current_sector;
    uint8_t keys_found;
    size_t dict_keys_total;
    size_t dict_keys_current;
    bool is_key_attack;
    uint8_t key_attack_current_sector;
    bool is_card_present;
    // Latched at RequestMode, where the poller takes our dump; not is_card_present, which drops
    // again on CardLost -- a Skip after the card is pulled must still adopt what was recovered.
    bool poller_has_card_data;
    MfClassicNestedPhase nested_phase;
    MfClassicPrngType prng_type;
    MfClassicBackdoor backdoor;
    uint16_t nested_target_key;
    uint16_t msb_count;
    bool enhanced_dict;
    uint16_t current_key_idx; // Current key index for CUID dictionary mode
    uint8_t*
        cuid_key_indices_bitmap; // Bitmap of key indices present in CUID dictionary (256 bits = 32 bytes)
} NfcMfClassicDictAttackContext;

typedef struct {
    KeysDict* dict;
    bool auth_success;
    bool is_card_present;
    size_t dict_keys_total;
    size_t dict_keys_current;
} NfcMfUltralightCDictContext;

// Same shape as the UL-C dict context. Isolation between the UL-C and UL-AES attacks comes from the
// two separate NfcApp fields (mf_ultralight_c_dict_context vs mf_ultralight_aes_dict_context), not
// this alias; the typedef is only for readability.
typedef NfcMfUltralightCDictContext NfcMfUltralightAesDictContext;

typedef struct {
    // User keys are tried before the built-in system dictionary, both within a single poller pass
    // so no recovered key is lost between phases. Either handle may be NULL (file absent / empty).
    KeysDict* user_dict;
    KeysDict* system_dict;
    bool on_system_dict; // false: still feeding user keys; true: user exhausted, feeding system keys
    uint8_t sectors_total;
    uint8_t sectors_read;
    uint8_t current_sector;
    uint8_t keys_found;
    size_t dict_keys_total;
    size_t dict_keys_current;
    // The poller has no NextSector event, so the scene restarts the combined key stream whenever
    // RequestKey's target changes between requests. The target is a sector key (sector, key_type)
    // or an admin key (admin_type); these track the previous request across both.
    bool request_seen;
    bool last_is_admin;
    uint8_t last_sector;
    uint8_t last_key_type;
    uint8_t last_admin_type;
    // Per-UID key cache (/ext/nfc/.cache), populated from a prior save. When present, its key for the
    // current target is offered before the dictionaries so a known card authenticates on the first
    // try; cache_key_fed guards it to one offer per target (a re-keyed card then falls to the dicts).
    MfPlusKeyCache* key_cache;
    bool cache_key_fed;
} NfcMfPlusDictAttackContext;

typedef enum {
    NfcMfUltralightCWriteDictIdle, /**< No dict open; safe to open either dict. */
    NfcMfUltralightCWriteDictUser, /**< User dict currently open. */
    NfcMfUltralightCWriteDictSystem, /**< System dict currently open. */
    NfcMfUltralightCWriteDictExhausted, /**< All dicts tried; do not re-open. */
} NfcMfUltralightCWriteDictState;

typedef struct {
    bool copy_key; /**< True = overwrite target 3DES key with source key pages. */
    NfcMfUltralightCWriteDictState dict_state; /**< Which dict is open for write-phase auth. */
} NfcMfUltralightCWriteContext;

/**
 * @brief UL-C key recovery scene state, defined in the mf_ultralight protocol-support plugin.
 *
 * Opaque here on purpose: only that plugin's scene touches it, and the app has no reason to
 * carry the attack's layout around.
 */
typedef struct MfUltralightCRecoveryContext MfUltralightCRecoveryContext;
typedef struct MfUltralightCRestoreContext MfUltralightCRestoreContext;

struct NfcApp {
    DialogsApp* dialogs;
    Storage* storage;
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    NotificationApp* notifications;
    SceneManager* scene_manager;

    char text_store[NFC_TEXT_STORE_SIZE + 1];
    FuriString* text_box_store;
    uint8_t byte_input_store[NFC_BYTE_INPUT_STORE_SIZE];

    NfcDetectedProtocols* detected_protocols;

    RpcAppSystem* rpc_ctx;
    NfcRpcState rpc_state;
    // Set from the RPC thread before the AppExit that saves the log is sent
    bool rpc_mfc_emulation_log;
    // Set from the RPC thread before LoadFile, read as MFC emulation starts. Implies the log
    bool rpc_mfc_emulation_live;

    // Common Views
    Submenu* submenu;
    VariableItemList* variable_item_list;
    DialogEx* dialog_ex;
    Popup* popup;
    Loading* loading;
    Loading* loading_label;
    TextInput* text_input;
    ByteInput* byte_input;
    TextBox* text_box;
    Widget* widget;
    DetectReader* detect_reader;
    DictAttack* dict_attack;

    Nfc* nfc;
    NfcPoller* poller;
    NfcScanner* scanner;
    NfcListener* listener;
    NfcTrace* trace;
    NfcTraceMode trace_mode;

    FelicaAuthenticationContext* felica_auth;
    MfUltralightAuth* mf_ul_auth;
    SlixUnlock* slix_unlock;
    NfcMfClassicDictAttackContext nfc_dict_context;
    NfcMfUltralightCDictContext mf_ultralight_c_dict_context;
    NfcMfUltralightAesDictContext mf_ultralight_aes_dict_context;
    NfcMfPlusDictAttackContext mf_plus_dict_context;
    NfcMfUltralightCWriteContext mf_ultralight_c_write_context;
    /**
     * @brief UL-C key recovery, live only while that scene is on screen.
     *
     * Heap-allocated by the scene rather than inlined here: it carries a 40-nonce sample buffer
     * that has no business being resident for the life of the app, or on a scene stack.
     */
    MfUltralightCRecoveryContext* mf_ultralight_c_recovery_context;
    /** @brief UL-C key restore, live only while that scene is on screen. */
    MfUltralightCRestoreContext* mf_ultralight_c_restore_context;
    Mfkey32Logger* mfkey32_logger;
    NfcKeyDictType key_dict_type; /**< Which user key dictionary the key scenes act on. */
    MfClassicKeyCache* mfc_key_cache;
    CompositeApiResolver* api_resolver;
    NfcProtocolSupport* protocol_support;
    NfcSupportedCards* nfc_supported_cards;

    NfcDevice* nfc_device;
    Iso14443_3aData* iso14443_3a_edit_data;
    FuriString* file_path;
    FuriString* file_name;
    FuriTimer* timer;
    // The current scene's on_exit has run; see nfc_app_stop_scenes(). Last, so the plugins' view
    // of the fields above stays the same
    bool scenes_stopped;
};

typedef enum {
    NfcViewMenu,
    NfcViewVarItemList,
    NfcViewDialogEx,
    NfcViewPopup,
    NfcViewLoading,
    NfcViewTextInput,
    NfcViewByteInput,
    NfcViewTextBox,
    NfcViewWidget,
    NfcViewDictAttack,
    NfcViewDetectReader,
    NfcViewLoadingLabel,
} NfcView;

typedef enum {
    NfcSceneSaveConfirmStateDetectReader,
    NfcSceneSaveConfirmStateCrackNonces,
} NfcSceneSaveConfirmState;

#ifdef __cplusplus
extern "C" {
#endif

void nfc_text_store_set(NfcApp* nfc, const char* text, ...);

void nfc_text_store_clear(NfcApp* nfc);

/** The app's VariableItemList, added to the view dispatcher on first use, cursor on top. */
VariableItemList* nfc_get_variable_item_list(NfcApp* nfc);

void nfc_blink_read_start(NfcApp* nfc);

void nfc_blink_emulate_start(NfcApp* nfc);

void nfc_blink_detect_start(NfcApp* nfc);

void nfc_blink_stop(NfcApp* nfc);

void nfc_show_loading_popup(void* context, bool show);

// Asks for a card to be held to the Flipper, under header
void nfc_show_hold_card_popup(NfcApp* nfc, const char* header);

// Like nfc_show_loading_popup, but with a text label beside the spinner (e.g. naming a slow load).
void nfc_show_loading_label_popup(void* context, const char* text, bool show);

// Shows/updates a bar under an open nfc_show_loading_label_popup's label; 0.0f to 1.0f.
void nfc_set_loading_label_progress(void* context, float progress);

bool nfc_has_shadow_file(NfcApp* instance);

bool nfc_save_shadow_file(NfcApp* instance);

bool nfc_delete_shadow_file(NfcApp* instance);

bool nfc_save(NfcApp* instance);

bool nfc_delete(NfcApp* instance);

bool nfc_delete_file(NfcApp* instance, const FuriString* path);

bool nfc_load_from_file_select(NfcApp* instance);

bool nfc_load_file(NfcApp* instance, FuriString* path, bool show_dialog);

bool nfc_save_file(NfcApp* instance, FuriString* path);

void nfc_append_filename_string_when_present(NfcApp* instance, FuriString* string);

void nfc_app_run_external(NfcApp* nfc, const char* app_path);

/**
 * Runs the current scene's on_exit, at most once. Exit paths call it before stopping the view
 * dispatcher; nfc_app() calls it again after the dispatcher returns, because loader close and
 * nfc_app_run_external() stop it without leaving the scene, emulation still running.
 */
void nfc_app_stop_scenes(NfcApp* instance);

#ifdef __cplusplus
}
#endif
