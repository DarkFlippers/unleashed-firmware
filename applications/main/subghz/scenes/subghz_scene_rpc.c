#include "../subghz_i.h"

#include <lib/subghz/blocks/custom_btn.h>
#include <lib/subghz/blocks/generic.h>
#include "applications/main/subghz/helpers/subghz_txrx_i.h"

typedef enum {
    SubGhzRpcStateIdle,
    SubGhzRpcStateLoaded,
    SubGhzRpcStateTx,
} SubGhzRpcState;

void subghz_scene_rpc_on_enter(void* context) {
    SubGhz* subghz = context;
    scene_manager_set_scene_state(subghz->scene_manager, SubGhzSceneRpc, SubGhzRpcStateIdle);
}

static void subghz_format_file_name_tmp(SubGhz* subghz) {
    FuriString* file_name;
    file_name = furi_string_alloc();
    path_extract_filename(subghz->file_path, file_name, true);
    snprintf(
        subghz->file_name_tmp, SUBGHZ_MAX_LEN_NAME, "loaded\n%s", furi_string_get_cstr(file_name));
    furi_string_free(file_name);
}

static void subghz_scene_rpc_emulation_show(SubGhz* subghz) {
    Popup* popup = subghz->popup;

    subghz_format_file_name_tmp(subghz);
    popup_set_header(popup, "Sub-GHz", 89, 42, AlignCenter, AlignBottom);
    popup_set_icon(popup, 0, 12, &I_RFIDDolphinSend_97x61);
    popup_set_text(popup, subghz->file_name_tmp, 89, 44, AlignCenter, AlignTop);

    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdPopup);

    notification_message(subghz->notifications, &sequence_display_backlight_on);
}

bool subghz_scene_rpc_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;
    SubGhzRpcState state = scene_manager_get_scene_state(subghz->scene_manager, SubGhzSceneRpc);

    if(event.type == SceneManagerEventTypeCustom) {
        consumed = true;
        if(event.event == SubGhzCustomEventSceneExit) {
            scene_manager_stop(subghz->scene_manager);
            view_dispatcher_stop(subghz->view_dispatcher);
            rpc_system_app_confirm(subghz->rpc_ctx, true);
        } else if(event.event == SubGhzCustomEventSceneRpcSessionClose) {
            scene_manager_stop(subghz->scene_manager);
            view_dispatcher_stop(subghz->view_dispatcher);
        } else if(
            event.event == SubGhzCustomEventSceneRpcButtonPress ||
            event.event == SubGhzCustomEventSceneRpcButtonPressRelease) {
            // RAW TX from the APP when button is held for full TX = SubGhzCustomEventSceneRpcButtonPressRelease
            bool result = false;
            if(state == SubGhzRpcStateLoaded) {
                // START endless TX until user release button
                // variable used in protocol yield for endless TX
                subghz_block_generic_global.endless_tx = true;
                switch(
                    subghz_txrx_tx_start(subghz->txrx, subghz_txrx_get_fff_data(subghz->txrx))) {
                case SubGhzTxRxStartTxStateErrorOnlyRx:
                    subghz_block_generic_global.endless_tx = false;
                    rpc_system_app_set_error_code(
                        subghz->rpc_ctx, RpcAppSystemErrorCodeRegionLock);
                    rpc_system_app_set_error_text(
                        subghz->rpc_ctx,
                        "Transmission on this frequency is restricted in your settings");
                    break;
                case SubGhzTxRxStartTxStateErrorParserOthers:
                    subghz_block_generic_global.endless_tx = false;
                    rpc_system_app_set_error_code(
                        subghz->rpc_ctx, RpcAppSystemErrorCodeInternalParse);
                    rpc_system_app_set_error_text(
                        subghz->rpc_ctx, "Error in protocol parameters description");
                    break;
                case SubGhzTxRxStartTxStateErrorNoMemory:
                    subghz_block_generic_global.endless_tx = false;
                    rpc_system_app_set_error_code(
                        subghz->rpc_ctx, RpcAppSystemErrorCodeInternalParse);
                    rpc_system_app_set_error_text(subghz->rpc_ctx, "Not enough memory");
                    break;

                case SubGhzTxRxStartTxStateOk:
                    result = true;
                    subghz_blink_start(subghz);
                    scene_manager_set_scene_state(
                        subghz->scene_manager, SubGhzSceneRpc, SubGhzRpcStateTx);
                    break;
                }
            }
            rpc_system_app_confirm(subghz->rpc_ctx, result);
        } else if(event.event == SubGhzCustomEventSceneRpcButtonRelease) {
            bool result = false;
            if(state == SubGhzRpcStateTx) {
                // user release button
                // set endless TX to OFF and switch off TX in section event.type == SceneManagerEventTypeTick
                subghz_block_generic_global.endless_tx = false;
                result = true;
            }
            // This will be called in EventTypeTick after TX is really stopped
            // scene_manager_set_scene_state(
            //     subghz->scene_manager, SubGhzSceneRpc, SubGhzRpcStateIdle);
            rpc_system_app_confirm(subghz->rpc_ctx, result);
        } else if(event.event == SubGhzCustomEventSceneRpcLoad) {
            bool result = false;
            if(state == SubGhzRpcStateIdle) {
                // The scene can load one file after another
                subghz_txrx_reset_dynamic_and_custom_btns(subghz->txrx);
                furi_string_set(subghz->file_path, subghz->file_path_tmp);
                if(subghz_key_load(subghz, furi_string_get_cstr(subghz->file_path), false)) {
                    subghz_scene_rpc_emulation_show(subghz);
                    scene_manager_set_scene_state(
                        subghz->scene_manager, SubGhzSceneRpc, SubGhzRpcStateLoaded);
                    result = true;
                } else {
                    rpc_system_app_set_error_code(subghz->rpc_ctx, RpcAppSystemErrorCodeParseFile);
                    rpc_system_app_set_error_text(subghz->rpc_ctx, "Cannot parse file");
                }
            }
            rpc_system_app_confirm(subghz->rpc_ctx, result);
        }
    } else if(event.type == SceneManagerEventTypeTick) {
        // if hardware TX finished then stop TX correctly
        if(subghz_devices_is_async_complete_tx(subghz->txrx->radio_device) &&
           !subghz_block_generic_global.endless_tx) {
            //bool result = false;
            if(state == SubGhzRpcStateTx) {
                subghz_txrx_stop(subghz->txrx);
                subghz_blink_stop(subghz);
                //result = true;
            }
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneRpc, SubGhzRpcStateIdle);
            // We call confirm only on button events, not every time we stop TX since there will be no event code?!?!? Why this was here...
            //rpc_system_app_confirm(subghz->rpc_ctx, result);
        } else {
            // For RAW files, restart TX while endless TX is enabled.
            if((state == SubGhzRpcStateTx) && subghz_block_generic_global.endless_tx &&
               (subghz_get_load_type_file(subghz) == SubGhzLoadTypeFileRaw) &&
               subghz_devices_is_async_complete_tx(subghz->txrx->radio_device)) {
                if(subghz_txrx_tx_start(subghz->txrx, subghz_txrx_get_fff_data(subghz->txrx)) !=
                   SubGhzTxRxStartTxStateOk) {
                    subghz_block_generic_global.endless_tx = false;
                    subghz_txrx_stop(subghz->txrx);
                    subghz_blink_stop(subghz);
                    scene_manager_set_scene_state(
                        subghz->scene_manager, SubGhzSceneRpc, SubGhzRpcStateIdle);
                }
            }
        }
    }
    return consumed;
}

void subghz_scene_rpc_on_exit(void* context) {
    SubGhz* subghz = context;

    SubGhzRpcState state = scene_manager_get_scene_state(subghz->scene_manager, SubGhzSceneRpc);
    if(state == SubGhzRpcStateTx) {
        subghz_txrx_stop(subghz->txrx);
        subghz_blink_stop(subghz);
    }

    Popup* popup = subghz->popup;

    popup_set_header(popup, NULL, 0, 0, AlignCenter, AlignBottom);
    popup_set_text(popup, NULL, 0, 0, AlignCenter, AlignTop);
    popup_set_icon(popup, 0, 0, NULL);

    subghz_txrx_reset_dynamic_and_custom_btns(subghz->txrx);
}
