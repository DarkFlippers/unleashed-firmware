#include "mf_ultralight_extra_scenes.h"

#include "nfc/nfc_app_i.h"
#include "../../mf_ultralight_key_recovery.h"
#include <dolphin/dolphin.h>
#include <nfc/helpers/iso14443_crc.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight_poller.h>

#include "../../nfc_key_dict.h"

#define TAG "MfUltralightExtraScenes"

// Shared by both dictionary-attack scenes below.
enum {
    DictAttackStateUserDictInProgress,
    DictAttackStateSystemDictInProgress,
};

// ---- c_dict_attack -----------------------------------------------------
// TODO: Support card_detected properly

static NfcCommand
    nfc_mf_ultralight_c_dict_attack_worker_callback(NfcGenericEvent event, void* context) {
    furi_assert(context);
    furi_assert(event.event_data);
    furi_assert(event.protocol == NfcProtocolMfUltralight);
    NfcCommand command = NfcCommandContinue;
    NfcApp* instance = context;
    MfUltralightPollerEvent* poller_event = event.event_data;

    if(poller_event->type == MfUltralightPollerEventTypeRequestMode) {
        poller_event->data->poller_mode = MfUltralightPollerModeDictAttack;
        command = NfcCommandContinue;
    } else if(poller_event->type == MfUltralightPollerEventTypeRequestKey) {
        MfUltralightC3DesAuthKey key = {};
        if(keys_dict_get_next_key(
               instance->mf_ultralight_c_dict_context.dict,
               key.data,
               sizeof(MfUltralightC3DesAuthKey))) {
            poller_event->data->key_request_data.key = key;
            poller_event->data->key_request_data.key_provided = true;
            instance->mf_ultralight_c_dict_context.dict_keys_current++;

            if(instance->mf_ultralight_c_dict_context.dict_keys_current % 10 == 0) {
                view_dispatcher_send_custom_event(
                    instance->view_dispatcher, NfcCustomEventDictAttackDataUpdate);
            }
        } else {
            poller_event->data->key_request_data.key_provided = false;
        }
    } else if(poller_event->type == MfUltralightPollerEventTypeReadSuccess) {
        nfc_device_set_data(
            instance->nfc_device, NfcProtocolMfUltralight, nfc_poller_get_data(instance->poller));
        // Check if this is a successful authentication by looking at the poller's auth context
        const MfUltralightData* data = nfc_poller_get_data(instance->poller);

        // Update page information
        dict_attack_set_pages_read(instance->dict_attack, data->pages_read);
        dict_attack_set_pages_total(instance->dict_attack, data->pages_total);

        if(data->pages_read == data->pages_total) {
            // Full read indicates successful authentication in dict attack mode
            instance->mf_ultralight_c_dict_context.auth_success = true;
            dict_attack_set_key_found(instance->dict_attack, true);
        }
        view_dispatcher_send_custom_event(
            instance->view_dispatcher, NfcCustomEventDictAttackComplete);
        command = NfcCommandStop;
    }
    return command;
}

static void mf_ultralight_scene_c_dict_attack_dict_attack_result_callback(
    DictAttackEvent event,
    void* context) {
    furi_assert(context);
    NfcApp* instance = context;
    if(event == DictAttackEventSkipPressed) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventDictAttackSkip);
    }
}

static void mf_ultralight_scene_c_dict_attack_prepare_view(NfcApp* instance) {
    uint32_t state =
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneMfUltralightCDictAttack);

    // Set attack type to Ultralight C
    dict_attack_set_type(instance->dict_attack, DictAttackTypeMfUltralightC);

    // Guard: if a previous write phase left a dict handle open, close it now.
    // Without this, navigating write->back->read->dict-attack would open the same
    // file twice, corrupting VFS state and causing a ViewPort lockup.
    if(instance->mf_ultralight_c_dict_context.dict) {
        keys_dict_free(instance->mf_ultralight_c_dict_context.dict);
        instance->mf_ultralight_c_dict_context.dict = NULL;
        instance->mf_ultralight_c_write_context.dict_state = NfcMfUltralightCWriteDictIdle;
    }

    if(state == DictAttackStateUserDictInProgress) {
        do {
            if(!keys_dict_check_presence(NFC_APP_MF_ULTRALIGHT_C_DICT_USER_PATH)) {
                state = DictAttackStateSystemDictInProgress;
                break;
            }
            instance->mf_ultralight_c_dict_context.dict = keys_dict_alloc(
                NFC_APP_MF_ULTRALIGHT_C_DICT_USER_PATH,
                KeysDictModeOpenAlways,
                sizeof(MfUltralightC3DesAuthKey));
            if(keys_dict_get_total_keys(instance->mf_ultralight_c_dict_context.dict) == 0) {
                keys_dict_free(instance->mf_ultralight_c_dict_context.dict);
                state = DictAttackStateSystemDictInProgress;
                break;
            }
            dict_attack_set_header(instance->dict_attack, "MFUL C User Dictionary");
        } while(false);
    }
    if(state == DictAttackStateSystemDictInProgress) {
        instance->mf_ultralight_c_dict_context.dict = keys_dict_alloc(
            NFC_APP_MF_ULTRALIGHT_C_DICT_SYSTEM_PATH,
            KeysDictModeOpenExisting,
            sizeof(MfUltralightC3DesAuthKey));
        dict_attack_set_header(instance->dict_attack, "MFUL C System Dictionary");
    }

    instance->mf_ultralight_c_dict_context.dict_keys_total =
        keys_dict_get_total_keys(instance->mf_ultralight_c_dict_context.dict);
    dict_attack_set_total_dict_keys(
        instance->dict_attack, instance->mf_ultralight_c_dict_context.dict_keys_total);
    instance->mf_ultralight_c_dict_context.dict_keys_current = 0;
    dict_attack_set_current_dict_key(
        instance->dict_attack, instance->mf_ultralight_c_dict_context.dict_keys_current);

    // Set initial Ultralight C specific values
    dict_attack_set_key_found(instance->dict_attack, false);
    dict_attack_set_pages_total(instance->dict_attack, 48); // Ultralight C page count
    dict_attack_set_pages_read(instance->dict_attack, 0);

    dict_attack_set_callback(
        instance->dict_attack,
        mf_ultralight_scene_c_dict_attack_dict_attack_result_callback,
        instance);
    scene_manager_set_scene_state(instance->scene_manager, NfcSceneMfUltralightCDictAttack, state);
}

static void mf_ultralight_scene_c_dict_attack_on_enter(NfcApp* instance) {
    instance->mf_ul_auth->outcome = MfUltralightAuthOutcomeNone;
    scene_manager_set_scene_state(
        instance->scene_manager,
        NfcSceneMfUltralightCDictAttack,
        DictAttackStateUserDictInProgress);
    mf_ultralight_scene_c_dict_attack_prepare_view(instance);

    // Setup and start worker
    instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
    nfc_poller_start(instance->poller, nfc_mf_ultralight_c_dict_attack_worker_callback, instance);

    dict_attack_set_card_state(instance->dict_attack, true);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewDictAttack);
    nfc_blink_read_start(instance);
}

static bool mf_ultralight_scene_c_dict_attack_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    uint32_t state =
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneMfUltralightCDictAttack);

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventDictAttackComplete) {
            if(state == DictAttackStateUserDictInProgress) {
                if(instance->mf_ultralight_c_dict_context.auth_success) {
                    notification_message(instance->notifications, &sequence_success);
                    scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
                    dolphin_deed(DolphinDeedNfcReadSuccess);
                    consumed = true;
                } else {
                    nfc_poller_stop(instance->poller);
                    nfc_poller_free(instance->poller);
                    instance->poller = NULL;
                    keys_dict_free(instance->mf_ultralight_c_dict_context.dict);
                    instance->mf_ultralight_c_dict_context.dict = NULL;
                    scene_manager_set_scene_state(
                        instance->scene_manager,
                        NfcSceneMfUltralightCDictAttack,
                        DictAttackStateSystemDictInProgress);
                    mf_ultralight_scene_c_dict_attack_prepare_view(instance);
                    instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
                    nfc_poller_start(
                        instance->poller,
                        nfc_mf_ultralight_c_dict_attack_worker_callback,
                        instance);
                    consumed = true;
                }
            } else {
                // Could check if card is fully read here like MFC dict attack, but found key means fully read
                if(instance->mf_ultralight_c_dict_context.auth_success) {
                    notification_message(instance->notifications, &sequence_success);
                } else {
                    notification_message(instance->notifications, &sequence_semi_success);
                }
                scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
                dolphin_deed(DolphinDeedNfcReadSuccess);
                consumed = true;
            }
        } else if(event.event == NfcCustomEventDictAttackDataUpdate) {
            dict_attack_set_current_dict_key(
                instance->dict_attack, instance->mf_ultralight_c_dict_context.dict_keys_current);
            consumed = true;
        } else if(event.event == NfcCustomEventDictAttackSkip) {
            if(state == DictAttackStateUserDictInProgress) {
                nfc_poller_stop(instance->poller);
                nfc_poller_free(instance->poller);
                instance->poller = NULL;
                keys_dict_free(instance->mf_ultralight_c_dict_context.dict);
                instance->mf_ultralight_c_dict_context.dict = NULL;
                scene_manager_set_scene_state(
                    instance->scene_manager,
                    NfcSceneMfUltralightCDictAttack,
                    DictAttackStateSystemDictInProgress);
                mf_ultralight_scene_c_dict_attack_prepare_view(instance);
                instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
                nfc_poller_start(
                    instance->poller, nfc_mf_ultralight_c_dict_attack_worker_callback, instance);
            } else {
                notification_message(instance->notifications, &sequence_semi_success);
                scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
                dolphin_deed(DolphinDeedNfcReadSuccess);
            }
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_next_scene(instance->scene_manager, NfcSceneExitConfirm);
        consumed = true;
    }
    return consumed;
}

static void mf_ultralight_scene_c_dict_attack_on_exit(NfcApp* instance) {
    nfc_poller_stop(instance->poller);
    nfc_poller_free(instance->poller);
    instance->poller = NULL;
    scene_manager_set_scene_state(
        instance->scene_manager,
        NfcSceneMfUltralightCDictAttack,
        DictAttackStateUserDictInProgress);
    keys_dict_free(instance->mf_ultralight_c_dict_context.dict);
    instance->mf_ultralight_c_dict_context.dict = NULL;
    dict_attack_reset(instance->dict_attack);
    instance->mf_ultralight_c_dict_context.dict_keys_total = 0;
    instance->mf_ultralight_c_dict_context.dict_keys_current = 0;
    instance->mf_ultralight_c_dict_context.auth_success = false;
    instance->mf_ultralight_c_dict_context.is_card_present = false;
    nfc_blink_stop(instance);
}

// ---- aes_dict_attack ---------------------------------------------------
// Mirrors the Ultralight-C dictionary attack, but feeds 16-byte AES-128 keys to the poller's
// AES 3-pass auth. The poller tries one key per activation (a wrong key unselects the card), so
// the scene just streams keys from the user dict, then the system dict.

static NfcCommand
    nfc_mf_ultralight_aes_dict_attack_worker_callback(NfcGenericEvent event, void* context) {
    furi_assert(context);
    furi_assert(event.event_data);
    furi_assert(event.protocol == NfcProtocolMfUltralight);
    NfcCommand command = NfcCommandContinue;
    NfcApp* instance = context;
    MfUltralightPollerEvent* poller_event = event.event_data;

    if(poller_event->type == MfUltralightPollerEventTypeRequestMode) {
        poller_event->data->poller_mode = MfUltralightPollerModeDictAttack;
    } else if(poller_event->type == MfUltralightPollerEventTypeRequestKey) {
        MfUltralightAesKey key = {};
        if(keys_dict_get_next_key(
               instance->mf_ultralight_aes_dict_context.dict,
               key.data,
               sizeof(MfUltralightAesKey))) {
            poller_event->data->key_request_data.aes_key = key;
            poller_event->data->key_request_data.key_provided = true;
            instance->mf_ultralight_aes_dict_context.dict_keys_current++;

            if(instance->mf_ultralight_aes_dict_context.dict_keys_current % 10 == 0) {
                view_dispatcher_send_custom_event(
                    instance->view_dispatcher, NfcCustomEventDictAttackDataUpdate);
            }
        } else {
            poller_event->data->key_request_data.key_provided = false;
        }
    } else if(poller_event->type == MfUltralightPollerEventTypeAuthSuccess) {
        // A key authenticated. Record success from the auth event itself, not from a byte-perfect
        // 60-page read: a dropped frame during the post-auth read must not discard a found key.
        instance->mf_ultralight_aes_dict_context.auth_success = true;
        dict_attack_set_key_found(instance->dict_attack, true);
    } else if(
        poller_event->type == MfUltralightPollerEventTypeReadSuccess ||
        poller_event->type == MfUltralightPollerEventTypeReadFailed) {
        // ReadFailed also surfaces the ISO error path (card removed / comms glitch). Ending the
        // round here is what stops the poller from re-detecting and spinning forever.
        nfc_device_set_data(
            instance->nfc_device, NfcProtocolMfUltralight, nfc_poller_get_data(instance->poller));
        const MfUltralightData* data = nfc_poller_get_data(instance->poller);

        dict_attack_set_pages_read(instance->dict_attack, data->pages_read);
        dict_attack_set_pages_total(instance->dict_attack, data->pages_total);

        view_dispatcher_send_custom_event(
            instance->view_dispatcher, NfcCustomEventDictAttackComplete);
        command = NfcCommandStop;
    }
    return command;
}

static void
    mf_ultralight_scene_aes_dict_attack_result_callback(DictAttackEvent event, void* context) {
    furi_assert(context);
    NfcApp* instance = context;
    if(event == DictAttackEventSkipPressed) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventDictAttackSkip);
    }
}

static void mf_ultralight_scene_aes_dict_attack_prepare_view(NfcApp* instance) {
    uint32_t state =
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneMfUltralightAesDictAttack);

    dict_attack_set_type(instance->dict_attack, DictAttackTypeMfUltralightAES);

    // Guard: close any dict handle left open by a prior phase before opening another.
    if(instance->mf_ultralight_aes_dict_context.dict) {
        keys_dict_free(instance->mf_ultralight_aes_dict_context.dict);
        instance->mf_ultralight_aes_dict_context.dict = NULL;
    }

    if(state == DictAttackStateUserDictInProgress) {
        do {
            if(!keys_dict_check_presence(NFC_APP_MF_ULTRALIGHT_AES_DICT_USER_PATH)) {
                state = DictAttackStateSystemDictInProgress;
                break;
            }
            instance->mf_ultralight_aes_dict_context.dict = keys_dict_alloc(
                NFC_APP_MF_ULTRALIGHT_AES_DICT_USER_PATH,
                KeysDictModeOpenAlways,
                sizeof(MfUltralightAesKey));
            if(keys_dict_get_total_keys(instance->mf_ultralight_aes_dict_context.dict) == 0) {
                keys_dict_free(instance->mf_ultralight_aes_dict_context.dict);
                instance->mf_ultralight_aes_dict_context.dict = NULL;
                state = DictAttackStateSystemDictInProgress;
                break;
            }
            dict_attack_set_header(instance->dict_attack, "MFUL AES User Dictionary");
        } while(false);
    }
    if(state == DictAttackStateSystemDictInProgress) {
        instance->mf_ultralight_aes_dict_context.dict = keys_dict_alloc(
            NFC_APP_MF_ULTRALIGHT_AES_DICT_SYSTEM_PATH,
            KeysDictModeOpenExisting,
            sizeof(MfUltralightAesKey));
        dict_attack_set_header(instance->dict_attack, "MFUL AES System Dictionary");
    }

    instance->mf_ultralight_aes_dict_context.dict_keys_total =
        keys_dict_get_total_keys(instance->mf_ultralight_aes_dict_context.dict);
    dict_attack_set_total_dict_keys(
        instance->dict_attack, instance->mf_ultralight_aes_dict_context.dict_keys_total);
    instance->mf_ultralight_aes_dict_context.dict_keys_current = 0;
    dict_attack_set_current_dict_key(
        instance->dict_attack, instance->mf_ultralight_aes_dict_context.dict_keys_current);

    dict_attack_set_key_found(instance->dict_attack, false);
    dict_attack_set_pages_total(
        instance->dict_attack, mf_ultralight_get_pages_total(MfUltralightTypeUltralightAES));
    dict_attack_set_pages_read(instance->dict_attack, 0);

    dict_attack_set_callback(
        instance->dict_attack, mf_ultralight_scene_aes_dict_attack_result_callback, instance);
    scene_manager_set_scene_state(
        instance->scene_manager, NfcSceneMfUltralightAesDictAttack, state);
}

static void mf_ultralight_scene_aes_dict_attack_on_enter(NfcApp* instance) {
    instance->mf_ul_auth->outcome = MfUltralightAuthOutcomeNone;
    scene_manager_set_scene_state(
        instance->scene_manager,
        NfcSceneMfUltralightAesDictAttack,
        DictAttackStateUserDictInProgress);
    mf_ultralight_scene_aes_dict_attack_prepare_view(instance);

    instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
    nfc_poller_start(
        instance->poller, nfc_mf_ultralight_aes_dict_attack_worker_callback, instance);

    dict_attack_set_card_state(instance->dict_attack, true);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewDictAttack);
    nfc_blink_read_start(instance);
}

// Tear down the user-dict phase and restart the poller against the system dictionary. The dict
// handle is freed by prepare_view's guard (poller is already stopped), so it isn't freed here.
static void mf_ultralight_scene_aes_dict_attack_restart_system(NfcApp* instance) {
    nfc_poller_stop(instance->poller);
    nfc_poller_free(instance->poller);
    instance->poller = NULL;
    scene_manager_set_scene_state(
        instance->scene_manager,
        NfcSceneMfUltralightAesDictAttack,
        DictAttackStateSystemDictInProgress);
    mf_ultralight_scene_aes_dict_attack_prepare_view(instance);
    instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
    nfc_poller_start(
        instance->poller, nfc_mf_ultralight_aes_dict_attack_worker_callback, instance);
}

static void mf_ultralight_scene_aes_dict_attack_finish(NfcApp* instance, bool success) {
    notification_message(
        instance->notifications, success ? &sequence_success : &sequence_semi_success);
    scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
    dolphin_deed(DolphinDeedNfcReadSuccess);
}

static bool
    mf_ultralight_scene_aes_dict_attack_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    uint32_t state =
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneMfUltralightAesDictAttack);

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventDictAttackComplete) {
            bool auth_success = instance->mf_ultralight_aes_dict_context.auth_success;
            if(state == DictAttackStateUserDictInProgress && !auth_success) {
                // User dict exhausted without success: fall through to the system dictionary.
                mf_ultralight_scene_aes_dict_attack_restart_system(instance);
            } else {
                mf_ultralight_scene_aes_dict_attack_finish(instance, auth_success);
            }
            consumed = true;
        } else if(event.event == NfcCustomEventDictAttackDataUpdate) {
            dict_attack_set_current_dict_key(
                instance->dict_attack, instance->mf_ultralight_aes_dict_context.dict_keys_current);
            consumed = true;
        } else if(event.event == NfcCustomEventDictAttackSkip) {
            if(state == DictAttackStateUserDictInProgress) {
                mf_ultralight_scene_aes_dict_attack_restart_system(instance);
            } else {
                mf_ultralight_scene_aes_dict_attack_finish(instance, false);
            }
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_next_scene(instance->scene_manager, NfcSceneExitConfirm);
        consumed = true;
    }
    return consumed;
}

static void mf_ultralight_scene_aes_dict_attack_on_exit(NfcApp* instance) {
    nfc_poller_stop(instance->poller);
    nfc_poller_free(instance->poller);
    instance->poller = NULL;
    scene_manager_set_scene_state(
        instance->scene_manager,
        NfcSceneMfUltralightAesDictAttack,
        DictAttackStateUserDictInProgress);
    keys_dict_free(instance->mf_ultralight_aes_dict_context.dict);
    instance->mf_ultralight_aes_dict_context.dict = NULL;
    dict_attack_reset(instance->dict_attack);
    instance->mf_ultralight_aes_dict_context.dict_keys_total = 0;
    instance->mf_ultralight_aes_dict_context.dict_keys_current = 0;
    instance->mf_ultralight_aes_dict_context.auth_success = false;
    nfc_blink_stop(instance);
}

// ---- unlock_menu -------------------------------------------------------
enum SubmenuIndex {
    SubmenuIndexMfUlUnlockMenuReader,
    SubmenuIndexMfUlUnlockMenuAmeebo,
    SubmenuIndexMfUlUnlockMenuXiaomi,
    SubmenuIndexMfUlUnlockMenuManual,
};

static void mf_ultralight_scene_unlock_menu_submenu_callback(void* context, uint32_t index) {
    NfcApp* nfc = context;

    view_dispatcher_send_custom_event(nfc->view_dispatcher, index);
}

static void mf_ultralight_scene_unlock_menu_on_enter(NfcApp* nfc) {
    Submenu* submenu = nfc->submenu;

    uint32_t state =
        scene_manager_get_scene_state(nfc->scene_manager, NfcSceneMfUltralightUnlockMenu);
    if(nfc_device_get_protocol(nfc->nfc_device) == NfcProtocolMfUltralight) {
        const MfUltralightData* mfu_data =
            nfc_device_get_data(nfc->nfc_device, NfcProtocolMfUltralight);
        // Hide for MFU-C since it uses 3DES
        if(mfu_data->type != MfUltralightTypeMfulC) {
            submenu_add_item(
                submenu,
                "Unlock With Reader",
                SubmenuIndexMfUlUnlockMenuReader,
                mf_ultralight_scene_unlock_menu_submenu_callback,
                nfc);
        }
    }
    submenu_add_item(
        submenu,
        "Auth As Ameebo",
        SubmenuIndexMfUlUnlockMenuAmeebo,
        mf_ultralight_scene_unlock_menu_submenu_callback,
        nfc);
    submenu_add_item(
        submenu,
        "Auth As Xiaomi Air Purifier",
        SubmenuIndexMfUlUnlockMenuXiaomi,
        mf_ultralight_scene_unlock_menu_submenu_callback,
        nfc);
    submenu_add_item(
        submenu,
        "Enter Password Manually",
        SubmenuIndexMfUlUnlockMenuManual,
        mf_ultralight_scene_unlock_menu_submenu_callback,
        nfc);
    submenu_set_selected_item(submenu, state);
    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewMenu);
}

static bool mf_ultralight_scene_unlock_menu_on_event(NfcApp* nfc, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubmenuIndexMfUlUnlockMenuManual) {
            nfc->mf_ul_auth->type = MfUltralightAuthTypeManual;
            scene_manager_next_scene(nfc->scene_manager, NfcSceneMfUltralightKeyInput);
            consumed = true;
        } else if(event.event == SubmenuIndexMfUlUnlockMenuAmeebo) {
            nfc->mf_ul_auth->type = MfUltralightAuthTypeAmiibo;
            scene_manager_next_scene(nfc->scene_manager, NfcSceneMfUltralightUnlockWarn);
            consumed = true;
        } else if(event.event == SubmenuIndexMfUlUnlockMenuXiaomi) {
            nfc->mf_ul_auth->type = MfUltralightAuthTypeXiaomi;
            scene_manager_next_scene(nfc->scene_manager, NfcSceneMfUltralightUnlockWarn);
            consumed = true;
        } else if(event.event == SubmenuIndexMfUlUnlockMenuReader) {
            nfc->mf_ul_auth->type = MfUltralightAuthTypeReader;
            scene_manager_next_scene(nfc->scene_manager, NfcSceneMfUltralightCapturePass);
            consumed = true;
        }
        scene_manager_set_scene_state(
            nfc->scene_manager, NfcSceneMfUltralightUnlockMenu, event.event);
    }
    return consumed;
}

static void mf_ultralight_scene_unlock_menu_on_exit(NfcApp* nfc) {
    submenu_reset(nfc->submenu);
}

// ---- unlock_warn -------------------------------------------------------
static void mf_ultralight_scene_unlock_warn_dialog_callback(DialogExResult result, void* context) {
    NfcApp* nfc = context;

    view_dispatcher_send_custom_event(nfc->view_dispatcher, result);
}

static void mf_ultralight_scene_unlock_warn_on_enter(NfcApp* nfc) {
    DialogEx* dialog_ex = nfc->dialog_ex;

    dialog_ex_set_context(dialog_ex, nfc);
    dialog_ex_set_result_callback(dialog_ex, mf_ultralight_scene_unlock_warn_dialog_callback);

    MfUltralightAuthType type = nfc->mf_ul_auth->type;
    if((type == MfUltralightAuthTypeReader) || (type == MfUltralightAuthTypeManual)) {
        // Build dialog text
        FuriString* password_str =
            furi_string_alloc_set_str("Try to unlock the card with\npassword: ");
        for(size_t i = 0; i < sizeof(nfc->mf_ul_auth->password.data); i++) {
            furi_string_cat_printf(password_str, "%02X ", nfc->mf_ul_auth->password.data[i]);
        }
        furi_string_cat_str(password_str, "\nWarning: incorrect password\nwill block the card!");
        nfc_text_store_set(nfc, furi_string_get_cstr(password_str));
        furi_string_free(password_str);

        const char* message = (type == MfUltralightAuthTypeReader) ? "Password Captured!" :
                                                                     "Risky Action!";
        dialog_ex_set_header(dialog_ex, message, 64, 0, AlignCenter, AlignTop);
        dialog_ex_set_text(dialog_ex, nfc->text_store, 64, 10, AlignCenter, AlignTop);
        dialog_ex_set_left_button_text(dialog_ex, "Cancel");
        dialog_ex_set_right_button_text(dialog_ex, "Continue");

        if(type == MfUltralightAuthTypeReader) {
            notification_message(nfc->notifications, &sequence_set_green_255);
        }
    } else {
        dialog_ex_set_header(dialog_ex, "Risky action!", 64, 4, AlignCenter, AlignTop);
        dialog_ex_set_text(
            dialog_ex, "Wrong password\ncan block your\ncard.", 4, 18, AlignLeft, AlignTop);
        dialog_ex_set_icon(dialog_ex, 83, 22, &I_WarningDolphinFlip_45x42);
        dialog_ex_set_center_button_text(dialog_ex, "OK");
    }

    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewDialogEx);
}

static bool mf_ultralight_scene_unlock_warn_on_event(NfcApp* nfc, SceneManagerEvent event) {
    bool consumed = false;

    MfUltralightAuthType type = nfc->mf_ul_auth->type;
    if((type == MfUltralightAuthTypeReader) || (type == MfUltralightAuthTypeManual)) {
        if(event.type == SceneManagerEventTypeCustom) {
            if(event.event == DialogExResultRight) {
                const NfcProtocol mfu_protocol[] = {NfcProtocolMfUltralight};
                nfc_detected_protocols_set(
                    nfc->detected_protocols, mfu_protocol, COUNT_OF(mfu_protocol));
                scene_manager_next_scene(nfc->scene_manager, NfcSceneRead);
                dolphin_deed(DolphinDeedNfcRead);
                consumed = true;
            } else if(event.event == DialogExResultLeft) {
                if(type == MfUltralightAuthTypeReader) {
                    consumed = scene_manager_search_and_switch_to_previous_scene(
                        nfc->scene_manager, NfcSceneMfUltralightUnlockMenu);
                } else {
                    consumed = scene_manager_previous_scene(nfc->scene_manager);
                }
            }
        } else if(event.type == SceneManagerEventTypeBack) {
            // Cannot press back
            consumed = true;
        }
    } else {
        if(event.type == SceneManagerEventTypeCustom) {
            if(event.event == DialogExResultCenter) {
                const NfcProtocol mfu_protocol[] = {NfcProtocolMfUltralight};
                nfc_detected_protocols_set(
                    nfc->detected_protocols, mfu_protocol, COUNT_OF(mfu_protocol));
                scene_manager_next_scene(nfc->scene_manager, NfcSceneRead);
                dolphin_deed(DolphinDeedNfcRead);
                consumed = true;
            }
        }
    }

    return consumed;
}

static void mf_ultralight_scene_unlock_warn_on_exit(NfcApp* nfc) {
    dialog_ex_reset(nfc->dialog_ex);
    nfc_text_store_clear(nfc);

    notification_message_block(nfc->notifications, &sequence_reset_green);
}

// ---- key_input ---------------------------------------------------------
static void mf_ultralight_scene_key_input_byte_input_callback(void* context) {
    NfcApp* nfc = context;

    view_dispatcher_send_custom_event(nfc->view_dispatcher, NfcCustomEventByteInputDone);
}

static void mf_ultralight_scene_key_input_on_enter(NfcApp* nfc) {
    // Setup view
    ByteInput* byte_input = nfc->byte_input;
    byte_input_set_header_text(byte_input, "Enter the password in hex");
    byte_input_set_result_callback(
        byte_input,
        mf_ultralight_scene_key_input_byte_input_callback,
        NULL,
        nfc,
        nfc->mf_ul_auth->password.data,
        4);
    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewByteInput);
}

static bool mf_ultralight_scene_key_input_on_event(NfcApp* nfc, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventByteInputDone) {
            scene_manager_next_scene(nfc->scene_manager, NfcSceneMfUltralightUnlockWarn);
            consumed = true;
        }
    }
    return consumed;
}

static void mf_ultralight_scene_key_input_on_exit(NfcApp* nfc) {
    // Clear view
    byte_input_set_result_callback(nfc->byte_input, NULL, NULL, NULL, NULL, 0);
    byte_input_set_header_text(nfc->byte_input, "");
}

// ---- capture_pass ------------------------------------------------------
static NfcCommand
    mf_ultralight_scene_capture_pass_worker_callback(NfcGenericEvent event, void* context) {
    NfcApp* instance = context;
    MfUltralightListenerEvent* mfu_event = event.event_data;
    MfUltralightAuth* mauth = instance->mf_ul_auth;

    if(mfu_event->type == MfUltralightListenerEventTypeAuth) {
        mauth->password = mfu_event->data->password;
        view_dispatcher_send_custom_event(
            instance->view_dispatcher, MfUltralightListenerEventTypeAuth);
    }

    return NfcCommandContinue;
}

static void mf_ultralight_scene_capture_pass_on_enter(NfcApp* instance) {
    // Setup view
    widget_add_string_multiline_element(
        instance->widget,
        54,
        30,
        AlignLeft,
        AlignCenter,
        FontPrimary,
        "Touch the\nreader to get\npassword...");
    widget_add_icon_element(instance->widget, 0, 15, &I_Modern_reader_18x34);
    widget_add_icon_element(instance->widget, 20, 12, &I_Move_flipper_26x39);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);

    // Start worker
    const MfUltralightData* data =
        nfc_device_get_data(instance->nfc_device, NfcProtocolMfUltralight);
    instance->listener = nfc_listener_alloc(instance->nfc, NfcProtocolMfUltralight, data);
    nfc_listener_start(
        instance->listener, mf_ultralight_scene_capture_pass_worker_callback, instance);

    nfc_blink_read_start(instance);
}

static bool mf_ultralight_scene_capture_pass_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == MfUltralightListenerEventTypeAuth) {
            notification_message(instance->notifications, &sequence_success);
            scene_manager_next_scene(instance->scene_manager, NfcSceneMfUltralightUnlockWarn);
            consumed = true;
        }
    }
    return consumed;
}

static void mf_ultralight_scene_capture_pass_on_exit(NfcApp* instance) {
    // Clear view
    nfc_listener_stop(instance->listener);
    nfc_listener_free(instance->listener);
    instance->listener = NULL;
    widget_reset(instance->widget);

    nfc_blink_stop(instance);
}

// ---- aes_dict_attack_warn ----------------------------------------------

// UL-AES has an AUTHLIM - failed keys can lock the card permanently

static void
    mf_ultralight_scene_aes_dict_attack_warn_dialog_callback(DialogExResult result, void* context) {
    NfcApp* nfc = context;

    view_dispatcher_send_custom_event(nfc->view_dispatcher, result);
}

static void mf_ultralight_scene_aes_dict_attack_warn_on_enter(NfcApp* nfc) {
    DialogEx* dialog_ex = nfc->dialog_ex;

    dialog_ex_set_context(dialog_ex, nfc);
    dialog_ex_set_result_callback(
        dialog_ex, mf_ultralight_scene_aes_dict_attack_warn_dialog_callback);

    dialog_ex_set_header(dialog_ex, "Risky action!", 64, 4, AlignCenter, AlignTop);
    dialog_ex_set_text(dialog_ex, "Wrong keys can\nblock this card", 4, 18, AlignLeft, AlignTop);
    dialog_ex_set_icon(dialog_ex, 83, 22, &I_WarningDolphinFlip_45x42);
    dialog_ex_set_left_button_text(dialog_ex, "Cancel");
    dialog_ex_set_right_button_text(dialog_ex, "Continue");

    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewDialogEx);
}

static bool
    mf_ultralight_scene_aes_dict_attack_warn_on_event(NfcApp* nfc, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == DialogExResultRight) {
            // Caller stores where to go next: the dictionary attack, a write, or a re-read
            // for Reveal UID. Not manual key entry - that route warns via DesAuthUnlockWarn.
            uint32_t next_scene = scene_manager_get_scene_state(
                nfc->scene_manager, NfcSceneMfUltralightAesDictAttackWarn);
            scene_manager_next_scene(nfc->scene_manager, next_scene);
            consumed = true;
        } else if(event.event == DialogExResultLeft) {
            consumed = scene_manager_previous_scene(nfc->scene_manager);
        }
    }

    return consumed;
}

static void mf_ultralight_scene_aes_dict_attack_warn_on_exit(NfcApp* nfc) {
    dialog_ex_reset(nfc->dialog_ex);
}

// ---- key_recovery ------------------------------------------------------
// Collects the challenges a companion app needs to brute-force a counterfeit UL-C's 3DES key.
// The collection erases that key; everything about why, and the rules for when it is allowed,
// is in mf_ultralight_key_recovery.h.
//
// These budgets pace one loop driven by a human holding a card to an antenna, so they are this
// scene's policy and carry its prefix - unlike the thresholds in mf_ultralight_key_recovery.h,
// which describe the card.

/**
 * @brief Transient failures allowed per step before giving up.
 *
 * Only for errors a steadier hand could fix. A card that answers and refuses is failed at once:
 * retrying it is indistinguishable on screen from "keep the card still" and never succeeds.
 */
#define KEY_RECOVERY_MAX_RETRIES (10)

/**
 * @brief Draw attempts allowed while judging the generator.
 *
 * Bounds attempts, not successes: a card that NAKs every AUTHENTICATE would otherwise sit on
 * "0 of 40" forever. Spending the budget hands the verdict to the gate, which is what turns it
 * into a refusal the user can read.
 */
#define KEY_RECOVERY_PRNG_MAX_ATTEMPTS (60)

/** An answered-but-empty nonce is tolerated this many times per step before it is a refusal. */
#define KEY_RECOVERY_MAX_ZERO_DRAWS (3)

/**
 * @brief How a failure message ends.
 *
 * Which of the two applies is the single most important thing on a failure screen, so they are
 * named once and concatenated at compile time rather than retyped per message.
 */
#define KEY_RECOVERY_TAIL_INTACT  "\nKey NOT erased."
#define KEY_RECOVERY_TAIL_PARTIAL "\nKey is PARTLY ERASED -\nre-run to continue."

typedef enum {
    MfUltralightCRecoveryStepProbe, /**< Read config, check the UID, identify the clone. */
    MfUltralightCRecoveryStepSample, /**< Draw nonces until the generator is judged. */
    MfUltralightCRecoveryStepWipe, /**< Zero the next key page. */
    MfUltralightCRecoveryStepNonce, /**< Sample the nonce for the state just created. */
    MfUltralightCRecoveryStepDone,
    MfUltralightCRecoveryStepFailed,
} MfUltralightCRecoveryStep;

/**
 * @brief Scene state. Written by the NFC worker thread, read by the UI thread.
 *
 * The UI may only read scalar progress fields - step, the counters, chip, failure. Showing a
 * composite such as a nonce or the UID would need synchronisation this deliberately does without.
 *
 * `data` is the part that reaches the disk, and it is committed after every mutation, so the file
 * is never behind this struct except once the run has failed.
 */
struct MfUltralightCRecoveryContext {
    MfUltralightCRecoveryData data;
    MfUltralightCRecoveryStep step;
    MfUltralightCRecoveryChip chip;
    uint8_t uid[ISO14443_3A_MAX_UID_SIZE];
    size_t uid_len;
    size_t nonce_count; /**< Usable draws stored in `nonces`. */
    size_t draw_attempts; /**< Draws tried, successful or not. */
    uint8_t retries; /**< Transient failures of the current step. Reset per step. */
    uint8_t zero_draws; /**< Empty answers in the current step. Reset per step. */
    const char* failure; /**< Set with the step; NULL until something refuses. */
    uint8_t nonces[MF_ULTRALIGHT_C_RECOVERY_PRNG_SAMPLES][MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE];
};

static void
    mf_ultralight_scene_key_recovery_fail(MfUltralightCRecoveryContext* ctx, const char* reason) {
    // Not furi_assert: release builds drop it, and that is exactly where a NULL would reach
    // nfc_text_store_set("%s", NULL).
    furi_check(reason);

    ctx->failure = reason;
    // The reason is the whole point of the failure screen, so publish it before the step that
    // sends the UI looking for it.
    __COMPILER_BARRIER();
    ctx->step = MfUltralightCRecoveryStepFailed;
}

/**
 * @brief Move to the next step, clearing the budgets that belong to the one being left.
 *
 * Both budgets are per-step on purpose: a couple of flaky draws while the key is still intact
 * must not spend the patience that the post-wipe steps need, where a lost draw costs a key state
 * that cannot be reproduced.
 */
static void mf_ultralight_scene_key_recovery_advance(
    MfUltralightCRecoveryContext* ctx,
    MfUltralightCRecoveryStep step) {
    ctx->retries = 0;
    ctx->zero_draws = 0;
    ctx->step = step;
}

/**
 * @brief Is this error worth another field cycle?
 *
 * A card that is gone or slow may be back next cycle. A card that answered and refused - a NAK,
 * a bad CRC, a rejected authentication - will refuse identically forever.
 *
 * Scene policy, not a property of the error: mf_ultralight_process_error() folds collision
 * failures and bad CRCs in with NAKs under MfUltralightErrorProtocol, so no single answer is
 * right for every caller. Here, giving up early is the cheap mistake and retrying forever is the
 * expensive one, because the screen saying "keep the card still" is also saying the key is
 * partly erased.
 */
static bool mf_ultralight_scene_key_recovery_error_is_transient(MfUltralightError error) {
    return (error == MfUltralightErrorNotPresent) || (error == MfUltralightErrorTimeout);
}

/** Charge a transient failure against the current step's budget, failing once it is spent. */
static void mf_ultralight_scene_key_recovery_retry(
    MfUltralightCRecoveryContext* ctx,
    const char* give_up_reason) {
    if(++ctx->retries >= KEY_RECOVERY_MAX_RETRIES) {
        mf_ultralight_scene_key_recovery_fail(ctx, give_up_reason);
    }
}

/**
 * @brief Does the card in the field carry the UID the caller expects?
 *
 * Both the challenge and restore files are keyed by UID, and a counterfeit's whole purpose is to
 * carry someone else's, so the UID in a loaded dump is not evidence about the card on the
 * antenna. Pages 0 and 1 hold it (see mf_ultralight_set_uid), and a READ of page 0 returns both.
 *
 * An unexpected UID length refuses rather than passes. A genuine Ultralight-C is always 7 bytes,
 * but a magic clone is exactly the card that can carry 4 - and these scenes exist for clones, so
 * the length is not a reason to skip the one check standing before the card is modified.
 */
static bool mf_ultralight_scene_key_recovery_uid_matches(
    const uint8_t* expected_uid,
    size_t expected_uid_len,
    const MfUltralightPageReadCommandData* read) {
    if(expected_uid_len != ISO14443_3A_UID_7_BYTES) return false;

    uint8_t uid[ISO14443_3A_UID_7_BYTES];
    memcpy(uid, read->page[0].data, 3);
    memcpy(uid + 3, read->page[1].data, 4);
    return memcmp(uid, expected_uid, sizeof(uid)) == 0;
}

/** One fingerprint probe. @p append_crc false sends the frame malformed, which is the point. */
static bool mf_ultralight_scene_key_recovery_probe_frame(
    MfUltralightPoller* poller,
    const uint8_t* cmd,
    size_t cmd_len,
    bool append_crc,
    BitBuffer* tx,
    BitBuffer* rx) {
    bit_buffer_copy_bytes(tx, cmd, cmd_len);
    if(append_crc) iso14443_crc_append(Iso14443CrcTypeA, tx);

    return mf_ultralight_poller_send_frame(poller, tx, rx, MF_ULTRALIGHT_POLLER_STANDARD_FWT_FC) ==
           MfUltralightErrorNone;
}

/**
 * @brief Identify the clone from how it answers two deliberately odd frames.
 *
 * Separate from do_probe() because the two BitBuffers must outlive every path through the
 * probing: there is no early return between the allocations and the frees, and keeping that true
 * is easier when it is the whole of a function rather than the middle of one.
 *
 * Returns its verdict rather than writing through a pointer, and that is load-bearing. It used to
 * take `MfUltralightCRecoveryChip*`, and because neither classifier writes on a negative verdict
 * the parameter was in/out in practice: whatever the caller had already put there survived a card
 * that answered nothing. do_probe() passed `&ctx->chip`, which on a resume holds the value read
 * from the challenge file, so the guard below compared the file's value against itself and
 * passed - on a genuine card wearing the cloned UID as readily as on the clone. A return value
 * cannot be pre-seeded.
 */
static MfUltralightCRecoveryChip
    mf_ultralight_scene_key_recovery_fingerprint(MfUltralightPoller* poller) {
    MfUltralightCRecoveryChip chip = MfUltralightCRecoveryChipUnknown;
    // Sized for whatever a clone decides to answer, not for the 11 bytes a well-behaved one
    // sends; the whole point of these frames is that the response is undocumented.
    BitBuffer* tx = bit_buffer_alloc(MF_ULTRALIGHT_C_RECOVERY_PROBE_BUFFER_SIZE);
    BitBuffer* rx = bit_buffer_alloc(MF_ULTRALIGHT_C_RECOVERY_PROBE_BUFFER_SIZE);

    // A bare AUTHENTICATE with no CRC: a USCUID-UL answers it with a deliberately wrong CRC
    // whose XOR against the correct one names the variant.
    const uint8_t uscuid_probe[] = {MF_ULTRALIGHT_CMD_AUTH};
    if(mf_ultralight_scene_key_recovery_probe_frame(
           poller, uscuid_probe, sizeof(uscuid_probe), false, tx, rx)) {
        mf_ultralight_c_recovery_classify_uscuid(
            bit_buffer_get_data(rx), bit_buffer_get_size_bytes(rx), &chip);
    }

    if(chip == MfUltralightCRecoveryChipUnknown) {
        const uint8_t feiju_probe[] = {MF_ULTRALIGHT_CMD_AUTH, 0x2F};
        if(mf_ultralight_scene_key_recovery_probe_frame(
               poller, feiju_probe, sizeof(feiju_probe), true, tx, rx)) {
            mf_ultralight_c_recovery_classify_feiju(
                bit_buffer_get_data(rx), bit_buffer_get_size_bytes(rx), &chip);
        }
    }

    bit_buffer_free(rx);
    bit_buffer_free(tx);
    return chip;
}

static void mf_ultralight_scene_key_recovery_do_probe(
    MfUltralightCRecoveryContext* ctx,
    MfUltralightPoller* poller) {
    // Pages 0-1 carry the UID, so this read identifies the card before anything is written.
    MfUltralightPageReadCommandData uid_read = {};
    MfUltralightPageReadCommandData config_read = {};
    MfUltralightError error = mf_ultralight_poller_read_page(poller, 0, &uid_read);

    if(error == MfUltralightErrorNone) {
        if(!mf_ultralight_scene_key_recovery_uid_matches(ctx->uid, ctx->uid_len, &uid_read)) {
            // Writing here would erase a card the challenge file does not describe, and file its
            // nonces under another card's UID - stranding both.
            mf_ultralight_scene_key_recovery_fail(
                ctx, "Different card than the\nsaved challenges." KEY_RECOVERY_TAIL_INTACT);
            return;
        }

        error =
            mf_ultralight_poller_read_page(poller, MF_ULTRALIGHT_C_CFG_FIRST_PAGE, &config_read);
    }

    if(error != MfUltralightErrorNone) {
        if(mf_ultralight_scene_key_recovery_error_is_transient(error)) {
            mf_ultralight_scene_key_recovery_retry(ctx, "Lost the card." KEY_RECOVERY_TAIL_INTACT);
        } else {
            // The card answered and refused: its config pages are themselves protected. Nothing
            // has been written, and the gate has the message for exactly this.
            FURI_LOG_E(TAG, "Config read refused (error %d)", error);
            mf_ultralight_scene_key_recovery_fail(
                ctx, mf_ultralight_c_recovery_gate_message(MfUltralightCRecoveryGateReadFailed));
        }
        return;
    }

    const MfUltralightCRecoveryChip probed = mf_ultralight_scene_key_recovery_fingerprint(poller);
    // What this run believes, for the screen and for the file a fresh run writes. The resume
    // guard below deliberately does not read it back - that is the bug this shape replaced.
    ctx->chip = probed;

    // Judged now rather than after the generator test, so an OTP-locked or AUTH0-protected card
    // is refused immediately instead of after dozens of draws.
    const MfUltralightCRecoveryGate config_gate = mf_ultralight_c_recovery_gate_config(
        (const uint8_t*)config_read.page, sizeof(config_read.page));
    if(!mf_ultralight_c_recovery_gate_is_ok(config_gate)) {
        mf_ultralight_scene_key_recovery_fail(
            ctx, mf_ultralight_c_recovery_gate_message(config_gate));
        return;
    }

    if(ctx->data.wiped_pages > 0) {
        // Resuming. The fingerprint is the only thing that can tell this card apart from a
        // genuine one wearing the same UID, and a genuine card does not answer those probes.
        //
        // Judged on `probed`, never on ctx->chip: the latter was seeded from the file on entry,
        // so comparing it here compared the file against itself and let a card that answered
        // nothing through - which is every genuine card.
        //
        // Both directions of disagreement refuse. A probed Unknown against a file that names a
        // clone is the dangerous one: it is what a genuine card looks like. The other way round
        // cannot happen (the file is written from a probe) but costs nothing to cover.
        if(probed != ctx->data.chip) {
            FURI_LOG_E(
                TAG, "Resumed card fingerprints as %d, file says %d", probed, ctx->data.chip);
            mf_ultralight_scene_key_recovery_fail(
                ctx,
                probed == MfUltralightCRecoveryChipUnknown ?
                    "This card answers nothing.\nA genuine card's key\nwould be destroyed." :
                    "This card is not the\none that was erased.\nRefusing to continue.");
            return;
        }
        // The erase already happened; the only route back is to finish collecting, so the
        // generator is not re-tested. Everything that could still refuse has just run.
        mf_ultralight_scene_key_recovery_advance(ctx, MfUltralightCRecoveryStepWipe);
        return;
    }

    // An unidentified chip is not a refusal: the generator verdict is what decides, and a clone
    // nobody has fingerprinted yet is still a clone. Giantec in particular cannot be identified
    // without a 7-bit REQA, which the MfUltralightPoller/Iso14443_3aPoller API does not offer
    // (it exists at the Nfc layer, see nfc_iso14443a_poller_trx_short_frame).
    mf_ultralight_scene_key_recovery_advance(ctx, MfUltralightCRecoveryStepSample);
}

static void mf_ultralight_scene_key_recovery_do_sample(
    MfUltralightCRecoveryContext* ctx,
    MfUltralightPoller* poller) {
    uint8_t nonce[MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE];
    ctx->draw_attempts++;
    const MfUltralightError error = mf_ultralight_poller_c_read_auth_nonce(poller, nonce);

    if(error != MfUltralightErrorNone) {
        // A failed draw is left out rather than stored empty: see the note on
        // mf_ultralight_c_recovery_prng_verdict().
        FURI_LOG_W(TAG, "Draw %zu failed (error %d)", ctx->draw_attempts, error);
    } else if(mf_ultralight_c_recovery_nonce_is_zero(nonce)) {
        // The card answered, with zeroes. Storing it would pin the verdict at Inconclusive for
        // the rest of the run and then blame the card's RNG for a draw that was never usable.
        FURI_LOG_E(TAG, "Draw %zu came back all zero", ctx->draw_attempts);
        if(++ctx->zero_draws >= KEY_RECOVERY_MAX_ZERO_DRAWS) {
            mf_ultralight_scene_key_recovery_fail(
                ctx, "Card keeps answering with\nan empty nonce." KEY_RECOVERY_TAIL_INTACT);
            return;
        }
    } else {
        furi_assert(ctx->nonce_count < MF_ULTRALIGHT_C_RECOVERY_PRNG_SAMPLES);
        memcpy(ctx->nonces[ctx->nonce_count++], nonce, sizeof(nonce));
    }

    size_t first_dup = 0;
    const MfUltralightCRecoveryPrng prng =
        mf_ultralight_c_recovery_prng_verdict(ctx->nonces[0], ctx->nonce_count, &first_dup);

    // A repeat settles it, so a weak card is usually judged in a handful of draws. Otherwise the
    // sample has to fill, or the attempt budget run out - bounding attempts rather than
    // successes is what stops a card that never answers from stalling here forever.
    const bool decided = (prng == MfUltralightCRecoveryPrngWeak) ||
                         (ctx->nonce_count >= MF_ULTRALIGHT_C_RECOVERY_PRNG_SAMPLES) ||
                         (ctx->draw_attempts >= KEY_RECOVERY_PRNG_MAX_ATTEMPTS);
    if(!decided) return;

    // Info, not debug: this is the evidence that authorises erasing the key, and the one line
    // worth having from a user reporting that a card behaved unexpectedly. FURI_LOG_D does not
    // survive a release build.
    FURI_LOG_I(
        TAG,
        "Generator verdict %d after %zu draws (%zu usable, repeat at %zu)",
        prng,
        ctx->draw_attempts,
        ctx->nonce_count,
        first_dup);

    const MfUltralightCRecoveryGate gate = mf_ultralight_c_recovery_gate_prng(prng);
    if(!mf_ultralight_c_recovery_gate_is_ok(gate)) {
        mf_ultralight_scene_key_recovery_fail(ctx, mf_ultralight_c_recovery_gate_message(gate));
        return;
    }

    // The first draw was taken with the key intact, so it is already the challenge for the
    // untouched key - there is no need to spend another field cycle on it.
    mf_ultralight_c_recovery_data_init(
        &ctx->data, ctx->uid, ctx->uid_len, ctx->chip, ctx->nonces[0]);
    if(!mf_ultralight_c_recovery_save(&ctx->data)) {
        mf_ultralight_scene_key_recovery_fail(
            ctx, "Could not write to\nthe SD card." KEY_RECOVERY_TAIL_INTACT);
        return;
    }
    mf_ultralight_scene_key_recovery_advance(ctx, MfUltralightCRecoveryStepWipe);
}

static void mf_ultralight_scene_key_recovery_do_wipe(
    MfUltralightCRecoveryContext* ctx,
    MfUltralightPoller* poller) {
    const MfUltralightPage zero = {};
    const uint8_t page = mf_ultralight_c_recovery_next_key_page(&ctx->data);

    const MfUltralightError error = mf_ultralight_poller_write_page(poller, page, &zero);
    if(error == MfUltralightErrorNone) {
        mf_ultralight_scene_key_recovery_advance(ctx, MfUltralightCRecoveryStepNonce);
        return;
    }

    // wiped_pages only advances once the matching nonce is recorded, so a failed write leaves
    // the file describing the card exactly as it still is: the page can simply be retried.
    const bool partly_erased = (ctx->data.wiped_pages != 0);

    if(mf_ultralight_scene_key_recovery_error_is_transient(error)) {
        mf_ultralight_scene_key_recovery_retry(
            ctx,
            partly_erased ? "Lost the card." KEY_RECOVERY_TAIL_PARTIAL :
                            "Lost the card." KEY_RECOVERY_TAIL_INTACT);
        return;
    }

    // A NAK is the card refusing the write, not a hand moving: the lock bit and AUTH0 said this
    // page was writable and it is not. Retrying cannot change that.
    FURI_LOG_E(TAG, "Page %02X refused a write (error %d)", page, error);
    mf_ultralight_scene_key_recovery_fail(
        ctx,
        partly_erased ? "Card refused the write." KEY_RECOVERY_TAIL_PARTIAL :
                        "Card refused the write." KEY_RECOVERY_TAIL_INTACT);
}

static void mf_ultralight_scene_key_recovery_do_nonce(
    MfUltralightCRecoveryContext* ctx,
    MfUltralightPoller* poller) {
    uint8_t nonce[MF_ULTRALIGHT_C_RECOVERY_NONCE_SIZE];

    // This is the one step where the card is further erased than the file records: do_wipe() has
    // already zeroed the page. That is safe only because re-writing zeroes over an already-zero
    // page is a no-op, so a retry lands on the same key state and the nonce still matches its
    // label. The state itself cannot be reproduced once the next page goes, so an unusable draw
    // must be retried rather than recorded.
    const MfUltralightError error = mf_ultralight_poller_c_read_auth_nonce(poller, nonce);
    if(error != MfUltralightErrorNone) {
        if(mf_ultralight_scene_key_recovery_error_is_transient(error)) {
            mf_ultralight_scene_key_recovery_retry(
                ctx, "Lost the card." KEY_RECOVERY_TAIL_PARTIAL);
        } else {
            FURI_LOG_E(TAG, "Nonce draw refused (error %d)", error);
            mf_ultralight_scene_key_recovery_fail(
                ctx, "Card stopped answering." KEY_RECOVERY_TAIL_PARTIAL);
        }
        return;
    }

    if(mf_ultralight_c_recovery_nonce_is_zero(nonce)) {
        FURI_LOG_E(TAG, "Nonce for key state %u came back all zero", ctx->data.wiped_pages + 1);
        if(++ctx->zero_draws >= KEY_RECOVERY_MAX_ZERO_DRAWS) {
            mf_ultralight_scene_key_recovery_fail(
                ctx, "Page zeroed but the card\nsent an empty nonce." KEY_RECOVERY_TAIL_PARTIAL);
        }
        return;
    }

    mf_ultralight_c_recovery_data_add_nonce(&ctx->data, nonce);
    if(!mf_ultralight_c_recovery_save(&ctx->data)) {
        mf_ultralight_scene_key_recovery_fail(
            ctx,
            "Could not save.\nKey is PARTLY ERASED.\nFix the SD card and\nreopen Recover Key.");
        return;
    }

    mf_ultralight_scene_key_recovery_advance(
        ctx,
        mf_ultralight_c_recovery_is_complete(&ctx->data) ? MfUltralightCRecoveryStepDone :
                                                           MfUltralightCRecoveryStepWipe);
}

static NfcCommand
    mf_ultralight_scene_key_recovery_worker_callback(NfcGenericEventEx event, void* context) {
    furi_assert(event.poller);
    furi_assert(event.parent_event_data);
    furi_assert(context);

    NfcApp* instance = context;
    MfUltralightCRecoveryContext* ctx = instance->mf_ultralight_c_recovery_context;
    furi_assert(ctx);
    const Iso14443_3aPollerEvent* iso14443_3a_event = event.parent_event_data;

    // Anything but Ready means the card is not usable this cycle. Power-cycling and waiting is
    // the right answer either way: the user is holding a card against an antenna by hand.
    if(iso14443_3a_event->type != Iso14443_3aPollerEventTypeReady) return NfcCommandReset;

    switch(ctx->step) {
    case MfUltralightCRecoveryStepProbe:
        mf_ultralight_scene_key_recovery_do_probe(ctx, event.poller);
        break;
    case MfUltralightCRecoveryStepSample:
        mf_ultralight_scene_key_recovery_do_sample(ctx, event.poller);
        break;
    case MfUltralightCRecoveryStepWipe:
        mf_ultralight_scene_key_recovery_do_wipe(ctx, event.poller);
        break;
    case MfUltralightCRecoveryStepNonce:
        mf_ultralight_scene_key_recovery_do_nonce(ctx, event.poller);
        break;
    case MfUltralightCRecoveryStepDone:
    case MfUltralightCRecoveryStepFailed:
        break;
    }

    if(ctx->step == MfUltralightCRecoveryStepDone) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventPollerSuccess);
        return NfcCommandStop;
    }
    if(ctx->step == MfUltralightCRecoveryStepFailed) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventPollerFailure);
        return NfcCommandStop;
    }

    // Unconditionally: every step that stays put has moved a counter the screen shows, and
    // making the redraw conditional is what left a stalled step looking like a frozen screen.
    view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventWorkerUpdate);

    // Every step wants a fresh field: the nonce generator is only reset by a power cycle, and
    // the collection is meaningless if consecutive draws share one session.
    return NfcCommandReset;
}

static void mf_ultralight_scene_key_recovery_update_view(NfcApp* instance) {
    MfUltralightCRecoveryContext* ctx = instance->mf_ultralight_c_recovery_context;

    switch(ctx->step) {
    case MfUltralightCRecoveryStepProbe:
        nfc_text_store_set(instance, "\e#Checking the card\e#");
        break;
    case MfUltralightCRecoveryStepSample:
        // Attempts against the attempt bound: a flaky card would otherwise be shown passing a
        // limit it is not measured against.
        nfc_text_store_set(
            instance,
            "\e#Testing the card's RNG\e#\n%zu of %d draws\nKey still intact",
            ctx->draw_attempts,
            KEY_RECOVERY_PRNG_MAX_ATTEMPTS);
        break;
    case MfUltralightCRecoveryStepWipe:
    case MfUltralightCRecoveryStepNonce:
        // This is the only screen shown while the key is being destroyed, so it has to say so:
        // a user who walks away here must not mistake it for the gate having refused.
        // Bold rather than shouted: the line said KEY PARTLY ERASED in capitals because that
        // was the only emphasis a plain string element had. A text box has one that does not
        // cost legibility on a 64-pixel screen.
        nfc_text_store_set(
            instance,
            "%s\n\e#Key partly erased\e#\nCollected %u of %d\n%s",
            mf_ultralight_c_recovery_chip_name(ctx->chip),
            ctx->data.wiped_pages + 1,
            MF_ULTRALIGHT_C_RECOVERY_STEPS,
            ctx->retries ? "Retrying..." : "Keep the card still");
        break;
    case MfUltralightCRecoveryStepDone:
        // Not "the only copy is on the SD card", which this screen used to say and which is
        // false: what the SD card holds is challenges, and the key is in no file anywhere. It
        // has to be computed from them. A user told there is a copy may go looking for it, or
        // may not understand why the app is needed at all. The challenge file's own header has
        // always said this correctly; the screen did not.
        nfc_text_store_set(
            instance,
            "\e#Challenges collected\e#\nThe card's key is gone. These challenges are the only way back to it - recover it in qUnleashed.");
        break;
    case MfUltralightCRecoveryStepFailed:
        nfc_text_store_set(instance, "%s", ctx->failure);
        break;
    }

    widget_reset(instance->widget);
    // A text box rather than a string element: it renders the \e# markup the lines above use,
    // and it wraps, so a failure string does not have to carry its own line breaks. Full screen,
    // because neither scene draws a button.
    widget_add_text_box_element(
        instance->widget, 0, 0, 128, 64, AlignCenter, AlignCenter, instance->text_store, false);
}

static void mf_ultralight_scene_key_recovery_on_enter(NfcApp* instance) {
    // Before anything is erased: the app's hand-back writes into the restore folder over RPC and
    // cannot create it, so the folder has to exist by the time the user reaches that step.
    mf_ultralight_c_recovery_prepare_folders();

    // The firmware allocator zeroes; see the note on pvPortMalloc in furi/core/memmgr.c.
    MfUltralightCRecoveryContext* ctx = malloc(sizeof(MfUltralightCRecoveryContext));
    instance->mf_ultralight_c_recovery_context = ctx;

    size_t uid_len = 0;
    const uint8_t* uid = nfc_device_get_uid(instance->nfc_device, &uid_len);
    memcpy(ctx->uid, uid, uid_len);
    ctx->uid_len = uid_len;

    bool start_poller = true;
    switch(mf_ultralight_c_recovery_load(&ctx->data, ctx->uid, ctx->uid_len)) {
    case MfUltralightCRecoveryLoadResumable:
        ctx->chip = ctx->data.chip;
        if(mf_ultralight_c_recovery_is_complete(&ctx->data)) {
            ctx->step = MfUltralightCRecoveryStepDone;
            start_poller = false;
        } else {
            // Always through Probe, never straight to Wipe. Probe is read-only, and it is what
            // checks the UID, re-reads the config for the lock and AUTH0 refusals, and confirms
            // the fingerprint still matches the file - the only way to tell this card from a
            // genuine one wearing the same UID. Probe then decides whether to resume or, for a
            // file saved before the first page was written, sample the generator like a fresh
            // run: with wiped_pages == 0 the key is still intact and has to be earned.
            ctx->step = MfUltralightCRecoveryStepProbe;
        }
        break;
    case MfUltralightCRecoveryLoadDamaged:
        mf_ultralight_scene_key_recovery_fail(
            ctx,
            "Challenge file for this\ncard is unreadable.\nErase extent unknown.\nSee /nfc/.ulc_recovery");
        start_poller = false;
        break;
    case MfUltralightCRecoveryLoadNone:
        ctx->step = MfUltralightCRecoveryStepProbe;
        break;
    }

    mf_ultralight_scene_key_recovery_update_view(instance);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);

    if(start_poller) {
        instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
        nfc_poller_start_ex(
            instance->poller, mf_ultralight_scene_key_recovery_worker_callback, instance);
        nfc_blink_read_start(instance);
    } else {
        // Terminal before the worker ever ran, so nothing will dispatch the outcome: these two
        // paths would otherwise be the only silent ones in the scene, and one of them means the
        // card may already be unrecoverable.
        notification_message(
            instance->notifications,
            (ctx->step == MfUltralightCRecoveryStepDone) ? &sequence_success : &sequence_error);
    }
}

static bool mf_ultralight_scene_key_recovery_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventWorkerUpdate) {
            mf_ultralight_scene_key_recovery_update_view(instance);
            consumed = true;
        } else if(
            (event.event == NfcCustomEventPollerSuccess) ||
            (event.event == NfcCustomEventPollerFailure)) {
            notification_message(
                instance->notifications,
                (event.event == NfcCustomEventPollerSuccess) ? &sequence_success :
                                                               &sequence_error);
            // The run is over: stop signalling an active read behind a terminal screen whose
            // failure messages all look like "keep holding the card".
            nfc_blink_stop(instance);
            mf_ultralight_scene_key_recovery_update_view(instance);
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        // Going back one scene lands on the warning dialog, which would re-offer the erase as
        // the way out of a screen that just refused it. Leave to the card menu instead.
        consumed = scene_manager_search_and_switch_to_previous_scene(
                       instance->scene_manager, NfcSceneReadMenu) ||
                   scene_manager_search_and_switch_to_previous_scene(
                       instance->scene_manager, NfcSceneSavedMenu);
    }

    return consumed;
}

static void mf_ultralight_scene_key_recovery_on_exit(NfcApp* instance) {
    if(instance->poller) {
        nfc_poller_stop(instance->poller);
        nfc_poller_free(instance->poller);
        instance->poller = NULL;
    }
    nfc_blink_stop(instance);
    widget_reset(instance->widget);

    free(instance->mf_ultralight_c_recovery_context);
    instance->mf_ultralight_c_recovery_context = NULL;
}

// ---- key_recovery_warn -------------------------------------------------

static void
    mf_ultralight_scene_key_recovery_warn_dialog_callback(DialogExResult result, void* context) {
    NfcApp* nfc = context;
    view_dispatcher_send_custom_event(nfc->view_dispatcher, result);
}

static void mf_ultralight_scene_key_recovery_warn_on_enter(NfcApp* nfc) {
    DialogEx* dialog_ex = nfc->dialog_ex;

    dialog_ex_set_context(dialog_ex, nfc);
    dialog_ex_set_result_callback(
        dialog_ex, mf_ultralight_scene_key_recovery_warn_dialog_callback);

    // The cost has to be on this screen, not in the menu label: it is the last point where the
    // card has a key at all. Afterwards the key is on neither the card nor the SD card - the
    // challenges are what remain, and the key has to be computed from them.
    //
    // Laid out like the two warning dialogs above it in this file - unlock_warn and
    // aes_dict_attack_warn - because a destructive confirmation that looks unlike the app's
    // other destructive confirmations reads as a different kind of screen. Same icon, same
    // corner, same left-aligned text beside it. That costs a line of the message: the icon
    // starts at x=83, so the text has about fourteen characters to a line.
    dialog_ex_set_header(dialog_ex, "Erases the key!", 64, 4, AlignCenter, AlignTop);
    dialog_ex_set_text(dialog_ex, "Only qUnleashed\ncan get it back.", 4, 18, AlignLeft, AlignTop);
    dialog_ex_set_icon(dialog_ex, 83, 22, &I_WarningDolphinFlip_45x42);
    dialog_ex_set_left_button_text(dialog_ex, "Cancel");
    dialog_ex_set_right_button_text(dialog_ex, "Continue");

    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewDialogEx);
}

static bool mf_ultralight_scene_key_recovery_warn_on_event(NfcApp* nfc, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == DialogExResultRight) {
            scene_manager_next_scene(nfc->scene_manager, NfcSceneMfUltralightKeyRecovery);
            consumed = true;
        } else if(event.event == DialogExResultLeft) {
            consumed = scene_manager_previous_scene(nfc->scene_manager);
        }
    }

    return consumed;
}

static void mf_ultralight_scene_key_recovery_warn_on_exit(NfcApp* nfc) {
    dialog_ex_reset(nfc->dialog_ex);
}

// ---- key_restore -------------------------------------------------------
// Writes a recovered key back onto the card and proves it by authenticating. Every step runs on
// an activation of its own - the worker returns NfcCommandReset between them - because these
// clones NAK a WRITE once a READ has happened in the same session. Pages count only once the
// card acknowledges them, so a transient failure resumes at the page that failed.

#define KEY_RESTORE_MAX_RETRIES (10)

typedef enum {
    MfUltralightCRestoreStepCheck,
    MfUltralightCRestoreStepWrite,
    MfUltralightCRestoreStepVerify,
    MfUltralightCRestoreStepDone,
    MfUltralightCRestoreStepFailed,
} MfUltralightCRestoreStep;

/**
 * @brief Said by every refusal that leaves a recovered key on the SD card.
 *
 * Which is all of them but one: there is nothing to keep when no restore file was found.
 */
#define KEY_RESTORE_TAIL_KEPT "\nKey kept - retry."

struct MfUltralightCRestoreContext {
    MfUltralightCRestoreStep step;
    uint8_t uid[ISO14443_3A_MAX_UID_SIZE];
    size_t uid_len;
    uint8_t key[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE];
    /**
     * @brief Which silicon the challenge file says this card is, Unknown if it had none.
     *
     * The restore writes a key without a warning screen, so it has to be sure the card on the
     * antenna is the counterfeit and not the genuine one it was cloned from - and those two
     * share a UID by construction. Only the fingerprint can tell them apart.
     */
    MfUltralightCRecoveryChip chip;
    uint8_t pages_written; /**< Key pages already on the card, 0..4. */
    uint8_t retries; /**< Transient failures of the current step. Reset per step. */
    const char* failure; /**< Set with the step; NULL until something refuses. */
    /**
     * @brief What became of the key off-card, decided once the card has proved it.
     *
     * On the screen rather than in a log line: it is the difference between the key surviving
     * this card and living only on it.
     */
    const char* dictionary_outcome;
};

static void
    mf_ultralight_scene_key_restore_fail(MfUltralightCRestoreContext* ctx, const char* reason) {
    // Not furi_assert: release builds drop it, and that is exactly where a NULL would reach
    // nfc_text_store_set("%s", NULL).
    furi_check(reason);

    ctx->failure = reason;
    // The reason is the whole point of the failure screen, so publish it before the step that
    // sends the UI looking for it.
    __COMPILER_BARRIER();
    ctx->step = MfUltralightCRestoreStepFailed;
}

/** Move to the next step, clearing the budget that belonged to the one being left. */
static void mf_ultralight_scene_key_restore_advance(
    MfUltralightCRestoreContext* ctx,
    MfUltralightCRestoreStep step) {
    ctx->retries = 0;
    ctx->step = step;
}

/** Charge a transient failure against the current step's budget, failing once it is spent. */
static void mf_ultralight_scene_key_restore_retry(
    MfUltralightCRestoreContext* ctx,
    const char* give_up_reason) {
    if(++ctx->retries >= KEY_RESTORE_MAX_RETRIES) {
        mf_ultralight_scene_key_restore_fail(ctx, give_up_reason);
    }
}

/** Translate a configuration refusal into restore wording: nothing here is about erasing. */
static const char* mf_ultralight_scene_key_restore_gate_message(MfUltralightCRecoveryGate gate) {
    switch(gate) {
    case MfUltralightCRecoveryGateOk:
        return NULL;
    case MfUltralightCRecoveryGateKeyLocked:
        return "Key pages are locked.\nThe key cannot be\nwritten back." KEY_RESTORE_TAIL_KEPT;
    case MfUltralightCRecoveryGateAuth0Protected:
        return "Key pages are read-\nprotected. Unlock the\ncard first." KEY_RESTORE_TAIL_KEPT;
    case MfUltralightCRecoveryGateReadFailed:
    case MfUltralightCRecoveryGateUnknown:
    case MfUltralightCRecoveryGatePrngGenuine:
    case MfUltralightCRecoveryGatePrngInconclusive:
        // The generator verdicts cannot arrive here: gate_config() never returns them, and
        // writing a key back has nothing to do with how the card draws nonces. Listed anyway,
        // with no default arm, so a refusal added to the enum breaks the build rather than
        // silently picking up the generic message below.
        break;
    }

    return "Card configuration could\nnot be read." KEY_RESTORE_TAIL_KEPT;
}

/**
 * @brief Identify the card and check it will take the write, read-only.
 *
 * Its own activation, and no write happens on it. These clones answer a WRITE with a NAK when a
 * READ came first in the same session - which is why
 * mf_ultralight_scene_key_recovery_do_wipe() writes on activations of their own too - so mixing
 * the two is what reports a perfectly writable card as refusing the write.
 */
static void mf_ultralight_scene_key_restore_do_check(
    MfUltralightCRestoreContext* ctx,
    MfUltralightPoller* poller) {
    // Pages 0-1 carry the UID, so this identifies the card before anything is written. A
    // counterfeit exists to wear another card's UID, so the dump this scene was entered from is
    // no evidence about the card actually on the antenna.
    MfUltralightPageReadCommandData uid_read = {};
    MfUltralightError error = mf_ultralight_poller_read_page(poller, 0, &uid_read);

    if(error == MfUltralightErrorNone) {
        if(!mf_ultralight_scene_key_recovery_uid_matches(ctx->uid, ctx->uid_len, &uid_read)) {
            mf_ultralight_scene_key_restore_fail(
                ctx, "Different card than the\nrecovered key." KEY_RESTORE_TAIL_KEPT);
            return;
        }

        MfUltralightPageReadCommandData config_read = {};
        error =
            mf_ultralight_poller_read_page(poller, MF_ULTRALIGHT_C_CFG_FIRST_PAGE, &config_read);
        if(error == MfUltralightErrorNone) {
            const MfUltralightCRecoveryGate gate = mf_ultralight_c_recovery_gate_config(
                (const uint8_t*)config_read.page, sizeof(config_read.page));
            if(!mf_ultralight_c_recovery_gate_is_ok(gate)) {
                mf_ultralight_scene_key_restore_fail(
                    ctx, mf_ultralight_scene_key_restore_gate_message(gate));
                return;
            }

            // A UID match cannot tell the counterfeit from the genuine card it was copied
            // from: carrying that UID is the counterfeit's entire purpose, and a factory
            // MF0ICU2 has AUTH0 = 0x30 with writable key pages, so it would sail through the
            // gate above and lose its key. The fingerprint is the only thing that separates
            // them, which is why the erase refuses on it too.
            const MfUltralightCRecoveryChip probed =
                mf_ultralight_scene_key_recovery_fingerprint(poller);

            if(probed == MfUltralightCRecoveryChipUnknown) {
                mf_ultralight_scene_key_restore_fail(
                    ctx,
                    "Not a counterfeit card.\nA genuine card's key\nwould be destroyed." KEY_RESTORE_TAIL_KEPT);
                return;
            }
            if((ctx->chip != MfUltralightCRecoveryChipUnknown) && (probed != ctx->chip)) {
                mf_ultralight_scene_key_restore_fail(
                    ctx, "Different chip than the\nerased card." KEY_RESTORE_TAIL_KEPT);
                return;
            }

            mf_ultralight_scene_key_restore_advance(ctx, MfUltralightCRestoreStepWrite);
            return;
        }
    }

    if(mf_ultralight_scene_key_recovery_error_is_transient(error)) {
        mf_ultralight_scene_key_restore_retry(ctx, "Lost the card." KEY_RESTORE_TAIL_KEPT);
    } else {
        mf_ultralight_scene_key_restore_fail(
            ctx, "Card stopped answering.\nKey not written." KEY_RESTORE_TAIL_KEPT);
    }
}

/** One key page per activation; see do_check() for why nothing else shares the session. */
static void mf_ultralight_scene_key_restore_do_write(
    MfUltralightCRestoreContext* ctx,
    MfUltralightPoller* poller) {
    // Bounds the card_order index below; the step machine is what keeps it true.
    furi_check(ctx->pages_written < MF_ULTRALIGHT_C_RESTORE_KEY_PAGES);

    const uint8_t page = MF_ULTRALIGHT_C_KEY_PAGE_FIRST + ctx->pages_written;

    // ctx->key is the key that authenticates; the pages hold it in a different order.
    uint8_t card_order[MF_ULTRALIGHT_C_AUTH_DES_KEY_SIZE];
    mf_ultralight_3des_key_swap_order(ctx->key, card_order);

    MfUltralightPage key_page = {};
    // Recomputed per page rather than cached: 16 bytes of context would outlive the four
    // activations it serves, each of which is a full power-cycle and anticollision.
    memcpy(
        key_page.data,
        card_order + ctx->pages_written * MF_ULTRALIGHT_PAGE_SIZE,
        MF_ULTRALIGHT_PAGE_SIZE);

    const MfUltralightError error = mf_ultralight_poller_write_page(poller, page, &key_page);

    if(error == MfUltralightErrorNone) {
        // Counted only once the card acknowledged it, so a retry resumes at the page that
        // failed rather than rewriting bytes that are already there. A landed page ends a step
        // whether or not the next one differs, which is what clears the retry budget.
        ctx->pages_written++;
        mf_ultralight_scene_key_restore_advance(
            ctx,
            (page == MF_ULTRALIGHT_C_KEY_PAGE_LAST) ? MfUltralightCRestoreStepVerify :
                                                      MfUltralightCRestoreStepWrite);
        return;
    }

    // A card that walked off part way through holds half the recovered key and half of
    // whatever was there before, so it authenticates with neither. Saying "lost the card" alone
    // reads identically to the check step, where nothing was written at all.
    const bool partly_written = (ctx->pages_written != 0);

    if(mf_ultralight_scene_key_recovery_error_is_transient(error)) {
        mf_ultralight_scene_key_restore_retry(
            ctx,
            partly_written ?
                "Lost the card mid-write.\nKey is PART written." KEY_RESTORE_TAIL_KEPT :
                "Lost the card." KEY_RESTORE_TAIL_KEPT);
        return;
    }

    FURI_LOG_E(
        TAG,
        "Page %02X refused a write (error %d), %u pages written",
        page,
        error,
        ctx->pages_written);
    mf_ultralight_scene_key_restore_fail(
        ctx,
        partly_written ?
            "The card refused the\nwrite. Key is PART\nwritten." KEY_RESTORE_TAIL_KEPT :
            "The card refused the\nwrite." KEY_RESTORE_TAIL_KEPT);
}

/**
 * @brief Authenticate with the key just written.
 *
 * The card itself is the only acceptable proof: a cracked key that does not authenticate must
 * not be allowed to delete the challenges it came from. Its own activation, like every other
 * step; see do_check().
 */
static void mf_ultralight_scene_key_restore_do_verify(
    MfUltralightCRestoreContext* ctx,
    MfUltralightPoller* poller) {
    MfUltralightC3DesAuthKey key = {};
    memcpy(key.data, ctx->key, sizeof(key.data));

    const MfUltralightError error = mf_ultralight_poller_c_authenticate(poller, &key);

    if(error == MfUltralightErrorNone) {
        mf_ultralight_scene_key_restore_advance(ctx, MfUltralightCRestoreStepDone);
    } else if(error == MfUltralightErrorAuth) {
        // The card finished the handshake and rejected the key, so the key really is wrong and
        // retrying writes the same bytes again.
        FURI_LOG_E(TAG, "Card rejected the restored key");
        mf_ultralight_scene_key_restore_fail(
            ctx,
            "The key did not work.\nIt is on the card now,\nbut unproven." KEY_RESTORE_TAIL_KEPT);
    } else if(mf_ultralight_scene_key_recovery_error_is_transient(error)) {
        mf_ultralight_scene_key_restore_retry(ctx, "Lost the card." KEY_RESTORE_TAIL_KEPT);
    } else {
        // Refused or garbled the exchange, which says nothing about the key - and these clones
        // are known to NAK a command that follows certain others. Worth the retry budget before
        // blaming a key that may be perfectly correct.
        FURI_LOG_E(TAG, "Verification exchange failed, error %d", error);
        mf_ultralight_scene_key_restore_retry(
            ctx,
            "Card would not finish\nthe check. Key written,\nunproven." KEY_RESTORE_TAIL_KEPT);
    }
}

static NfcCommand
    mf_ultralight_scene_key_restore_worker_callback(NfcGenericEventEx event, void* context) {
    furi_assert(event.poller);
    furi_assert(event.parent_event_data);
    furi_assert(context);

    NfcApp* instance = context;
    MfUltralightCRestoreContext* ctx = instance->mf_ultralight_c_restore_context;
    furi_assert(ctx);
    const Iso14443_3aPollerEvent* iso14443_3a_event = event.parent_event_data;

    // Anything but Ready means the card is not usable this cycle; power-cycling and waiting is
    // the right answer, since the user is holding a card against an antenna by hand.
    if(iso14443_3a_event->type != Iso14443_3aPollerEventTypeReady) return NfcCommandReset;

    // A switch, so adding a step breaks the build here as well as in update_view().
    switch(ctx->step) {
    case MfUltralightCRestoreStepCheck:
        mf_ultralight_scene_key_restore_do_check(ctx, event.poller);
        break;
    case MfUltralightCRestoreStepWrite:
        mf_ultralight_scene_key_restore_do_write(ctx, event.poller);
        break;
    case MfUltralightCRestoreStepVerify:
        mf_ultralight_scene_key_restore_do_verify(ctx, event.poller);
        break;
    case MfUltralightCRestoreStepDone:
    case MfUltralightCRestoreStepFailed:
        break;
    }

    if(ctx->step == MfUltralightCRestoreStepDone) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventPollerSuccess);
        return NfcCommandStop;
    }
    if(ctx->step == MfUltralightCRestoreStepFailed) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventPollerFailure);
        return NfcCommandStop;
    }

    view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventWorkerUpdate);
    return NfcCommandReset;
}

static void mf_ultralight_scene_key_restore_update_view(NfcApp* instance) {
    MfUltralightCRestoreContext* ctx = instance->mf_ultralight_c_restore_context;

    switch(ctx->step) {
    case MfUltralightCRestoreStepCheck:
        nfc_text_store_set(instance, "\e#Checking the card\e#");
        break;
    case MfUltralightCRestoreStepWrite:
        nfc_text_store_set(
            instance,
            "\e#Writing the key back\e#\nPage %u of %u\n%s",
            ctx->pages_written + 1U,
            MF_ULTRALIGHT_C_RESTORE_KEY_PAGES,
            ctx->retries ? "Retrying..." : "Keep the card still");
        break;
    case MfUltralightCRestoreStepVerify:
        nfc_text_store_set(
            instance,
            "\e#Checking the card took the key\e#\n%s",
            ctx->retries ? "Retrying..." : "Keep the card still");
        break;
    case MfUltralightCRestoreStepDone:
        nfc_text_store_set(
            instance, "\e#Key restored and verified\e#\n%s", ctx->dictionary_outcome);
        break;
    case MfUltralightCRestoreStepFailed:
        nfc_text_store_set(instance, "%s", ctx->failure);
        break;
    }

    widget_reset(instance->widget);

    // A text box rather than a string element: it renders the \e# markup the lines above use,
    // and it wraps, so a failure string does not have to carry its own line breaks. Full screen,
    // because neither scene draws a button.
    widget_add_text_box_element(
        instance->widget, 0, 0, 128, 64, AlignCenter, AlignCenter, instance->text_store, false);
}

/**
 * @brief Put the proven key somewhere that outlives this card, then drop the challenge file.
 *
 * In that order: the challenge file is the only other copy, so it goes last and only once the
 * key is confirmed to be somewhere else. A dictionary that would not take it keeps both files,
 * so the key still exists off the card.
 */
static void mf_ultralight_scene_key_restore_commit(NfcApp* instance) {
    MfUltralightCRestoreContext* ctx = instance->mf_ultralight_c_restore_context;

    NfcKeyDictImportStats stats = {};
    nfc_key_dict_import(NfcKeyDictTypeMfUltralightC, ctx->key, 1, &stats);

    // One predicate for both the message and the deletions, so the screen can never send the
    // user to a file this function has just removed. It is trustworthy because
    // keys_dict_add_key() now syncs the append before reporting success; a key counted as
    // already known was read off the disk, which is the same evidence.
    if(!stats.added && !stats.known) {
        FURI_LOG_E(TAG, "Dictionary would not take the key");
        ctx->dictionary_outcome = "Dictionary write failed:\nkey kept in .ulc_restore";
        return;
    }

    // No line breaks: the done screen is a text box and wraps these itself.
    ctx->dictionary_outcome = stats.added ? "Added to the UL-C dictionary." :
                                            "Already in the UL-C dictionary.";

    if(!mf_ultralight_c_restore_delete(ctx->uid, ctx->uid_len)) {
        // The key is safe, so this is not a failure - but the menu will keep offering a restore
        // that has already happened, and that needs explaining on the screen rather than in a
        // log nobody reads.
        ctx->dictionary_outcome = "In the dictionary.\nCould not clear\n.ulc_restore.";
    }

    // Only now, with the key confirmed elsewhere: these are the challenges that made it
    // recoverable. Checked, like the restore file above it - a failure leaves key material on
    // the card after the user has been told both files were cleared, and leaves this card in
    // the app's list inviting a re-crack of a card that is already done.
    if(!mf_ultralight_c_recovery_delete(ctx->uid, ctx->uid_len)) {
        ctx->dictionary_outcome = "In the dictionary.\nCould not clear\n.ulc_recovery.";
    }
}

static void mf_ultralight_scene_key_restore_on_enter(NfcApp* instance) {
    // The firmware allocator zeroes; see the note on pvPortMalloc in furi/core/memmgr.c.
    MfUltralightCRestoreContext* ctx = malloc(sizeof(MfUltralightCRestoreContext));
    instance->mf_ultralight_c_restore_context = ctx;

    size_t uid_len = 0;
    const uint8_t* uid = nfc_device_get_uid(instance->nfc_device, &uid_len);
    memcpy(ctx->uid, uid, uid_len);
    ctx->uid_len = uid_len;

    // Filled on the UI thread by commit(), long after the worker sets Done, so it cannot be
    // ordered behind the step the way `failure` is. A redraw queued before Done is drained
    // after it, and would otherwise format "%s" against NULL.
    ctx->dictionary_outcome = "Saving the key...";

    bool start_poller = true;
    switch(mf_ultralight_c_restore_load(ctx->key, ctx->uid, ctx->uid_len)) {
    case MfUltralightCRestoreLoadOk:
        ctx->step = MfUltralightCRestoreStepCheck;
        break;
    case MfUltralightCRestoreLoadDamaged:
        mf_ultralight_scene_key_restore_fail(
            ctx,
            "Cannot read the restore\nfile. See /nfc/"
            ".ulc_restore" KEY_RESTORE_TAIL_KEPT);
        start_poller = false;
        break;
    case MfUltralightCRestoreLoadNone:
        // Reachable: the menu offers this only when the file exists, but it can go away between
        // the menu being built and the scene being entered. No tail - there is nothing kept.
        mf_ultralight_scene_key_restore_fail(
            ctx, "No recovered key for\nthis card. Crack its\nchallenges in qUnleashed.");
        start_poller = false;
        break;
    }

    mf_ultralight_scene_key_restore_update_view(instance);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);

    if(start_poller) {
        // After the first frame and only on the path that uses it: best effort read of the chip
        // the erase recorded for this card, for do_check() to hold the card in the field to.
        // Absent or unreadable only costs the stricter of its two checks.
        MfUltralightCRecoveryData challenges = {};
        if(mf_ultralight_c_recovery_load(&challenges, ctx->uid, ctx->uid_len) ==
           MfUltralightCRecoveryLoadResumable) {
            ctx->chip = challenges.chip;
        }

        instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolMfUltralight);
        nfc_poller_start_ex(
            instance->poller, mf_ultralight_scene_key_restore_worker_callback, instance);
        nfc_blink_read_start(instance);
    } else {
        // Terminal before the worker ever ran, so nothing else will announce the outcome.
        notification_message(instance->notifications, &sequence_error);
    }
}

static bool mf_ultralight_scene_key_restore_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventWorkerUpdate) {
            mf_ultralight_scene_key_restore_update_view(instance);
            consumed = true;
        } else if(
            (event.event == NfcCustomEventPollerSuccess) ||
            (event.event == NfcCustomEventPollerFailure)) {
            // Storage work belongs here rather than in the worker: importing a key reads both
            // dictionary files end to end, and the poller thread must not be held for that.
            if(event.event == NfcCustomEventPollerSuccess) {
                mf_ultralight_scene_key_restore_commit(instance);
            }
            notification_message(
                instance->notifications,
                (event.event == NfcCustomEventPollerSuccess) ? &sequence_success :
                                                               &sequence_error);
            nfc_blink_stop(instance);
            mf_ultralight_scene_key_restore_update_view(instance);
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        consumed = scene_manager_search_and_switch_to_previous_scene(
                       instance->scene_manager, NfcSceneReadMenu) ||
                   scene_manager_search_and_switch_to_previous_scene(
                       instance->scene_manager, NfcSceneSavedMenu);
    }

    return consumed;
}

static void mf_ultralight_scene_key_restore_on_exit(NfcApp* instance) {
    if(instance->poller) {
        nfc_poller_stop(instance->poller);
        nfc_poller_free(instance->poller);
        instance->poller = NULL;
    }
    nfc_blink_stop(instance);
    widget_reset(instance->widget);

    free(instance->mf_ultralight_c_restore_context);
    instance->mf_ultralight_c_restore_context = NULL;
}

const NfcProtocolSupportExtraScene mf_ultralight_extra_scenes[MfUltralightExtraSceneNum] = {
    [MfUltralightExtraSceneCDictAttack] =
        {
            .on_enter = mf_ultralight_scene_c_dict_attack_on_enter,
            .on_event = mf_ultralight_scene_c_dict_attack_on_event,
            .on_exit = mf_ultralight_scene_c_dict_attack_on_exit,
        },
    [MfUltralightExtraSceneAesDictAttack] =
        {
            .on_enter = mf_ultralight_scene_aes_dict_attack_on_enter,
            .on_event = mf_ultralight_scene_aes_dict_attack_on_event,
            .on_exit = mf_ultralight_scene_aes_dict_attack_on_exit,
        },
    [MfUltralightExtraSceneUnlockMenu] =
        {
            .on_enter = mf_ultralight_scene_unlock_menu_on_enter,
            .on_event = mf_ultralight_scene_unlock_menu_on_event,
            .on_exit = mf_ultralight_scene_unlock_menu_on_exit,
        },
    [MfUltralightExtraSceneUnlockWarn] =
        {
            .on_enter = mf_ultralight_scene_unlock_warn_on_enter,
            .on_event = mf_ultralight_scene_unlock_warn_on_event,
            .on_exit = mf_ultralight_scene_unlock_warn_on_exit,
        },
    [MfUltralightExtraSceneKeyInput] =
        {
            .on_enter = mf_ultralight_scene_key_input_on_enter,
            .on_event = mf_ultralight_scene_key_input_on_event,
            .on_exit = mf_ultralight_scene_key_input_on_exit,
        },
    [MfUltralightExtraSceneKeyRecoveryWarn] =
        {
            .on_enter = mf_ultralight_scene_key_recovery_warn_on_enter,
            .on_event = mf_ultralight_scene_key_recovery_warn_on_event,
            .on_exit = mf_ultralight_scene_key_recovery_warn_on_exit,
        },
    [MfUltralightExtraSceneKeyRecovery] =
        {
            .on_enter = mf_ultralight_scene_key_recovery_on_enter,
            .on_event = mf_ultralight_scene_key_recovery_on_event,
            .on_exit = mf_ultralight_scene_key_recovery_on_exit,
        },
    [MfUltralightExtraSceneKeyRestore] =
        {
            .on_enter = mf_ultralight_scene_key_restore_on_enter,
            .on_event = mf_ultralight_scene_key_restore_on_event,
            .on_exit = mf_ultralight_scene_key_restore_on_exit,
        },
    [MfUltralightExtraSceneCapturePass] =
        {
            .on_enter = mf_ultralight_scene_capture_pass_on_enter,
            .on_event = mf_ultralight_scene_capture_pass_on_event,
            .on_exit = mf_ultralight_scene_capture_pass_on_exit,
        },
    [MfUltralightExtraSceneAesDictAttackWarn] =
        {
            .on_enter = mf_ultralight_scene_aes_dict_attack_warn_on_enter,
            .on_event = mf_ultralight_scene_aes_dict_attack_warn_on_event,
            .on_exit = mf_ultralight_scene_aes_dict_attack_warn_on_exit,
        },
};
