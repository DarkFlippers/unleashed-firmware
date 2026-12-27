#include "../subghz_i.h"

#include <lib/subghz/blocks/custom_btn.h>

#include "applications/main/subghz/helpers/subghz_txrx_i.h"
#include <lib/subghz/blocks/generic.h>
#include <lib/subghz/protocols/nice_flor_s.h>
#include <lib/subghz/protocols/public_api.h>

#define TAG "SubGhzSceneReceiverInfo"

static void subghz_scene_receiver_info_callback(SubGhzCustomEvent event, void* context) {
    furi_assert(context);
    SubGhz* subghz = context;

    view_dispatcher_send_custom_event(subghz->view_dispatcher, event);
}

static bool subghz_scene_receiver_info_update_parser(
    SubGhz* subghz,
    uint16_t* history_idx,
    uint16_t* history_total) {
    bool res = false;

    // RX goes on while this screen is up, and the receive callback keeps adding to the
    // history from the radio worker thread, so the entry is read under the lock that
    // callback writes under. The index is checked too: an entry that is not there reads as
    // a parse error instead of as whatever lies past the end of the list
    furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
    uint16_t total = subghz_history_get_item(subghz->history);
    if(history_idx) *history_idx = subghz->idx_menu_chosen;
    if(history_total) *history_total = total;

    if((subghz->idx_menu_chosen < total) &&
       subghz_txrx_load_decoder_by_name_protocol(
           subghz->txrx,
           subghz_history_get_protocol_name(subghz->history, subghz->idx_menu_chosen))) {
        // we are trying to deserialize without checking for errors, since it is assumed that we just received this chignal
        subghz_protocol_decoder_base_deserialize(
            subghz_txrx_get_decoder(subghz->txrx),
            subghz_history_get_raw_data(subghz->history, subghz->idx_menu_chosen));

        SubGhzRadioPreset* preset =
            subghz_history_get_radio_preset(subghz->history, subghz->idx_menu_chosen);

        //Edit TX power, if necessary.
        subghz_txrx_set_tx_power(preset->data, preset->data_size, subghz->tx_power);

        subghz_txrx_set_preset(
            subghz->txrx,
            furi_string_get_cstr(preset->name),
            preset->frequency,
            preset->data,
            preset->data_size);

        res = true;
    }
    furi_mutex_release(subghz->history_mutex);
    return res;
}

static void subghz_scene_receiver_info_draw(SubGhz* subghz) {
    uint16_t history_idx = 0;
    uint16_t history_total = 0;

    if(subghz_scene_receiver_info_update_parser(subghz, &history_idx, &history_total)) {
        FuriString* frequency_str = furi_string_alloc();
        FuriString* modulation_str = furi_string_alloc();
        FuriString* text = furi_string_alloc();

        subghz_txrx_get_frequency_and_modulation(
            subghz->txrx, frequency_str, modulation_str, false);
        subghz_protocol_decoder_base_get_string(subghz_txrx_get_decoder(subghz->txrx), text);

        /* A Nice O-Code frame received without its installer code carries no usable
         * serial or counter, so there is nothing worth saving and anything transmitted
         * would be a different code. Show the raw key only; the Nice O-Code app is what
         * recovers the installer code. */
        SubGhzProtocolDecoderBase* decoder = subghz_txrx_get_decoder(subghz->txrx);
        bool raw_only = (strcmp(decoder->protocol->name, SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME) == 0) &&
                        subghz_protocol_decoder_nice_flor_s_is_o_code_no_ic(decoder);

        bool show_save = !raw_only && subghz_txrx_protocol_is_serializable(subghz->txrx);
        // Removed static check
        bool show_send = !raw_only && subghz_txrx_protocol_is_transmittable(subghz->txrx, false);

        subghz_view_receiver_info_set_data(
            subghz->subghz_receiver_info,
            furi_string_get_cstr(frequency_str),
            furi_string_get_cstr(modulation_str),
            furi_string_get_cstr(text),
            show_save,
            show_send,
            history_idx,
            history_total);

        furi_string_free(frequency_str);
        furi_string_free(modulation_str);
        furi_string_free(text);
    } else {
        subghz_view_receiver_info_set_error(
            subghz->subghz_receiver_info, history_idx, history_total);
    }
}

// Decode RAW keeps the radio off: live signals would join the list decoded from the file
static void subghz_scene_receiver_info_resume_rx(SubGhz* subghz) {
    subghz->state_notifications = SubGhzNotificationStateIDLE;

    if(!scene_manager_has_previous_scene(subghz->scene_manager, SubGhzSceneDecodeRAW)) {
        subghz_txrx_rx_start(subghz->txrx);
        subghz_txrx_hopper_unpause(subghz->txrx);
        if(!subghz->history_full) {
            subghz->state_notifications = SubGhzNotificationStateRx;
        }
    }
}

void subghz_scene_receiver_info_on_enter(void* context) {
    SubGhz* subghz = context;

    subghz_custom_btns_reset();

    // The signal at idx_menu_chosen is open from here until the list is shown again. The
    // receiver scene has set this already; the Decode RAW list has not
    furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
    subghz->history_item_open = true;
    furi_mutex_release(subghz->history_mutex);

    subghz_view_receiver_info_set_callback(
        subghz->subghz_receiver_info, subghz_scene_receiver_info_callback, subghz);
    subghz_scene_receiver_info_draw(subghz);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdReceiverInfo);

    // A full history is not receiving, so nothing should blink here until it has room
    if(!subghz->history_full &&
       !scene_manager_has_previous_scene(subghz->scene_manager, SubGhzSceneDecodeRAW)) {
        subghz->state_notifications = SubGhzNotificationStateRx;
    }
}

bool subghz_scene_receiver_info_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubGhzCustomEventSceneReceiverInfoTxStart) {
            if(!subghz_scene_receiver_info_update_parser(subghz, NULL, NULL)) {
                return false;
            }
            //CC1101 Stop RX -> Start TX
            subghz_txrx_hopper_pause(subghz->txrx);
            // key concept: we start endless TX until user release OK button, and after this we send last
            // protocols repeats - this guarantee that one press OK will
            // be guarantee send the required minimum protocol data packets
            // for all of this we use subghz_block_generic_global.endless_tx in protocols _yield function.
            subghz->state_notifications = SubGhzNotificationStateTx;
            subghz_block_generic_global.endless_tx = true;
            // Looked up under the lock but sent outside it: starting TX stops RX, which
            // joins the worker thread, and that thread may be waiting for the lock. The
            // entry cannot go in the meantime, it is the open one
            furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
            FlipperFormat* fff_data =
                subghz_history_get_raw_data(subghz->history, subghz->idx_menu_chosen);
            furi_mutex_release(subghz->history_mutex);
            if(!subghz_tx_start(subghz, fff_data)) {
                subghz_block_generic_global.endless_tx = false;
                subghz_scene_receiver_info_resume_rx(subghz);
            }
            return true;
        } else if(event.event == SubGhzCustomEventSceneReceiverInfoTxStop) {
            //CC1101 Stop Tx -> next tick event Start RX
            // user release OK
            // we switch off endless_tx - that mean protocols yield finish endless transmission,
            // send upload "repeat=xx" times, and after will be stoped by the tick event down in this code
            // A send that never started leaves no hardware to wait for, and the wait
            // state would keep the LED blinking as though it had
            if(subghz->state_notifications == SubGhzNotificationStateTx) {
                subghz->state_notifications = SubGhzNotificationStateTxWait;
            }
            subghz_block_generic_global.endless_tx = false;

            return true;
        } else if(event.event == SubGhzCustomEventSceneReceiverInfoSave) {
            //CC1101 Stop RX -> Save
            subghz->state_notifications = SubGhzNotificationStateIDLE;
            subghz_txrx_hopper_set_state(subghz->txrx, SubGhzHopperStateOFF);

            subghz_txrx_stop(subghz->txrx);
            if(!subghz_scene_receiver_info_update_parser(subghz, NULL, NULL)) {
                return false;
            }

            if(subghz_txrx_protocol_is_serializable(subghz->txrx)) {
                subghz_file_name_clear(subghz);

                subghz->save_datetime =
                    subghz_history_get_datetime(subghz->history, subghz->idx_menu_chosen);
                subghz->save_datetime_set = true;
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSaveName);
            }
            return true;
        } else if(
            (event.event == SubGhzCustomEventSceneReceiverInfoPrev) ||
            (event.event == SubGhzCustomEventSceneReceiverInfoNext)) {
            if((subghz->state_notifications != SubGhzNotificationStateTx) &&
               (subghz->state_notifications != SubGhzNotificationStateTxWait)) {
                bool changed = false;
                furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
                uint16_t count = subghz_history_get_item(subghz->history);
                if(event.event == SubGhzCustomEventSceneReceiverInfoPrev) {
                    if((count > 0) && (subghz->idx_menu_chosen > 0)) {
                        subghz->idx_menu_chosen = (subghz->idx_menu_chosen >= count) ?
                                                      (count - 1) :
                                                      (subghz->idx_menu_chosen - 1);
                        changed = true;
                    }
                } else {
                    if((count > 0) && (subghz->idx_menu_chosen + 1 < count)) {
                        subghz->idx_menu_chosen++;
                        changed = true;
                    }
                }
                furi_mutex_release(subghz->history_mutex);
                if(changed) {
                    subghz_txrx_reset_dynamic_and_custom_btns(subghz->txrx);
                    subghz_scene_receiver_info_draw(subghz);
                }
            }
            return true;
        }
    } else if(event.type == SceneManagerEventTypeTick) {
        //this screen hops too, so it needs the same check the receiver has; there is no
        //radio indicator on it, so nothing to redraw when the answer changes
        subghz_txrx_radio_device_poll_active(subghz->txrx);
        if(subghz_txrx_hopper_get_state(subghz->txrx) != SubGhzHopperStateOFF) {
            subghz_txrx_hopper_update(subghz->txrx, subghz->last_settings->hopping_threshold);
        }
        furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
        uint16_t history_idx = subghz->idx_menu_chosen;
        uint16_t history_total = subghz_history_get_item(subghz->history);
        furi_mutex_release(subghz->history_mutex);
        subghz_view_receiver_info_set_index(
            subghz->subghz_receiver_info, history_idx, history_total);

        switch(subghz->state_notifications) {
        case SubGhzNotificationStateTx:
            notification_message(subghz->notifications, &sequence_blink_magenta_10);
            break;
        case SubGhzNotificationStateRx:
            notification_message(subghz->notifications, &sequence_blink_cyan_10);
            break;
        case SubGhzNotificationStateRxDone:
            notification_message(subghz->notifications, &sequence_blink_green_100);
            subghz->state_notifications = SubGhzNotificationStateRx;
            break;
        case SubGhzNotificationStateTxWait:
            // we wait until hardware TX finished and after stop TX and start RX, else just blink led
            if(!subghz_devices_is_async_complete_tx(subghz->txrx->radio_device)) {
                notification_message(subghz->notifications, &sequence_blink_magenta_10);
            } else {
                subghz_txrx_stop(subghz->txrx);
                // update screen
                subghz_scene_receiver_info_draw(subghz);
                subghz_scene_receiver_info_resume_rx(subghz);
            }
            break;
        default:
            break;
        }
    }
    return false;
}

void subghz_scene_receiver_info_on_exit(void* context) {
    SubGhz* subghz = context;

    // Left while sending: no release or tick follows, and Decode RAW does not stop the radio
    if((subghz->state_notifications == SubGhzNotificationStateTx) ||
       (subghz->state_notifications == SubGhzNotificationStateTxWait)) {
        subghz->state_notifications = SubGhzNotificationStateIDLE;
        subghz_txrx_stop(subghz->txrx);
    }

    subghz_view_receiver_info_reset(subghz->subghz_receiver_info);
    subghz_txrx_reset_dynamic_and_custom_btns(subghz->txrx);
}
