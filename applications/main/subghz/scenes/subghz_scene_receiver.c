#include "../subghz_i.h"
#include <dolphin/dolphin.h>
#include <lib/subghz/protocols/bin_raw.h>

const NotificationSequence subghz_sequence_rx = {
    &message_green_255,

    &message_display_backlight_on,

    &message_vibro_on,
    &message_note_c6,
    &message_delay_50,
    &message_sound_off,
    &message_vibro_off,

    &message_delay_50,
    NULL,
};

const NotificationSequence subghz_sequence_rx_locked = {
    &message_green_255,

    &message_display_backlight_on,

    &message_vibro_on,
    &message_note_c6,
    &message_delay_50,
    &message_sound_off,
    &message_vibro_off,

    &message_delay_500,

    &message_display_backlight_off,
    NULL,
};

// Four characters of the preset name fit while the count is two digits
static void subghz_scene_receiver_set_modulation(SubGhz* subghz, FuriString* out, size_t count) {
    FuriString* full = furi_string_alloc();
    subghz_txrx_get_frequency_and_modulation(subghz->txrx, NULL, full, true);
    furi_string_set_n(out, full, 0, (count > 2) ? 2 : 4);
    furi_string_free(full);
}

static void subghz_scene_receiver_update_statusbar(void* context) {
    SubGhz* subghz = context;
    FuriString* history_stat_str = furi_string_alloc();
    // The ring keeps making room, so the history never reads as full while it is on
    subghz->history_full = subghz_history_get_text_space_left(
        subghz->history,
        history_stat_str,
        SubGhzProtocolTypeStatic,
        subghz->last_settings->delete_old_signals);
    if(!subghz->history_full) {
        FuriString* frequency_str = furi_string_alloc();
        FuriString* modulation_str = furi_string_alloc();

#ifdef SUBGHZ_EXT_PRESET_NAME
        if(subghz_history_get_last_index(subghz->history) > 0) {
            subghz_txrx_get_frequency_and_modulation(subghz->txrx, frequency_str, NULL, false);
            subghz_scene_receiver_set_modulation(
                subghz, modulation_str, furi_string_size(history_stat_str));
        } else {
            FuriString* temp_str = furi_string_alloc();

            subghz_txrx_get_frequency_and_modulation(subghz->txrx, frequency_str, temp_str, true);
            furi_string_printf(
                modulation_str,
                "%s        Mod: %s",
                (subghz_txrx_radio_device_get(subghz->txrx) == SubGhzRadioDeviceTypeInternal) ?
                    "Int" :
                    "Ext",
                furi_string_get_cstr(temp_str));
            furi_string_free(temp_str);
        }
#else
        subghz_txrx_get_frequency_and_modulation(subghz->txrx, frequency_str, NULL, false);
        subghz_scene_receiver_set_modulation(
            subghz, modulation_str, furi_string_size(history_stat_str));
#endif

        subghz_view_receiver_add_data_statusbar(
            subghz->subghz_receiver,
            furi_string_get_cstr(frequency_str),
            furi_string_get_cstr(modulation_str),
            furi_string_get_cstr(history_stat_str),
            subghz_txrx_hopper_get_state(subghz->txrx) != SubGhzHopperStateOFF,
            READ_BIT(subghz->filter, SubGhzProtocolFlag_BinRAW) > 0,
            subghz->last_settings->delete_old_signals);

        furi_string_free(frequency_str);
        furi_string_free(modulation_str);
    } else {
        subghz_view_receiver_add_data_statusbar(
            subghz->subghz_receiver,
            furi_string_get_cstr(history_stat_str),
            "",
            "",
            subghz_txrx_hopper_get_state(subghz->txrx) != SubGhzHopperStateOFF,
            READ_BIT(subghz->filter, SubGhzProtocolFlag_BinRAW) > 0,
            subghz->last_settings->delete_old_signals);
        subghz->state_notifications = SubGhzNotificationStateIDLE;
    }
    furi_string_free(history_stat_str);

    subghz_view_receiver_set_radio_device_type(
        subghz->subghz_receiver, subghz_txrx_radio_device_get(subghz->txrx));
}

void subghz_scene_receiver_callback(SubGhzCustomEvent event, void* context) {
    furi_assert(context);
    SubGhz* subghz = context;
    view_dispatcher_send_custom_event(subghz->view_dispatcher, event);
}

// Drop the oldest signals until the incoming one fits, one at a time for as long as that
// gets closer to room. While plain heap is what is short it always does. Once a wide enough
// block is what is missing it only does when freed records merge, and a run of small ones
// never will, so the loop stops there rather than empty the list for nothing.
// Called with history_mutex held
static uint16_t subghz_scene_receiver_delete_old_signals(SubGhz* subghz, uint8_t type) {
    uint16_t deleted = 0;
    size_t widest = 0;
    while((subghz_history_get_last_index(subghz->history) > 0) &&
          subghz_history_is_full(subghz->history, type)) {
        // The signal that is open is the one Send, Save and the ignore list act on, so it is
        // never the one that goes. When it has become the oldest, the one after it goes instead
        const bool open_is_oldest = subghz->history_item_open && (subghz->idx_menu_chosen == 0);
        const uint16_t drop = open_is_oldest ? 1 : 0;
        if(drop >= subghz_history_get_last_index(subghz->history)) break;

        const size_t free_block = memmgr_heap_get_max_free_block();
        if((deleted != 0) && (free_block <= widest) &&
           !subghz_history_needs_heap(subghz->history, type)) {
            break;
        }
        widest = free_block;
        if(deleted == 0) {
            subghz_view_receiver_disable_draw_callback(subghz->subghz_receiver);
        }
        subghz_history_delete_item(subghz->history, drop);
        subghz_view_receiver_delete_item(subghz->subghz_receiver, drop);
        deleted++;
        // The open signal slid down with everything above the hole
        if(subghz->history_item_open && (drop < subghz->idx_menu_chosen)) {
            subghz->idx_menu_chosen--;
        }
    }
    if(deleted != 0) {
        subghz_view_receiver_enable_draw_callback(subghz->subghz_receiver);
        subghz_scene_receiver_update_statusbar(subghz);
        // With the list on screen the index is only the cursor's, kept for the next dialog.
        // With a signal open it is that signal's, and the cursor cannot say where it went:
        // the cursor jumps to a new signal that lands under it, and off screen the menu is empty
        if(!subghz->history_item_open) {
            subghz->idx_menu_chosen = subghz_view_receiver_get_idx_menu(subghz->subghz_receiver);
        }
    }
    return deleted;
}

static void subghz_scene_add_to_history_callback(
    SubGhzReceiver* receiver,
    SubGhzProtocolDecoderBase* decoder_base,
    void* context) {
    furi_assert(context);
    SubGhz* subghz = context;

    // The check can be moved to /lib/subghz/receiver.c, but may result in false positives
    if(!subghz->last_settings->ignore_list_on ||
       !subghz_ignore_list_get(subghz->ignore_list, decoder_base->protocol)) {
        // A decoded signal gets here on the radio worker thread (a BinRAW one from this
        // scene's tick), while the app's own thread reads the same list for Info, deletes
        // from it on Hold Right and rebuilds the view from it
        furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);

        SubGhzHistory* history = subghz->history;
        uint16_t idx = subghz_history_get_item(history);

        const bool ring = subghz->last_settings->delete_old_signals;
        SubGhzRadioPreset preset = subghz_txrx_get_preset(subghz->txrx);
        if(ring) {
            uint16_t deleted =
                subghz_scene_receiver_delete_old_signals(subghz, decoder_base->protocol->type);
            if(deleted != 0) {
                // Only lift the idle a full history left behind. The beep plays from the scene
                // tick, so a signal that landed less than a tick ago is still waiting on
                // RxDone - and every repeat of its burst comes through here and deletes again,
                // which is what used to eat it
                if(subghz->state_notifications == SubGhzNotificationStateIDLE) {
                    subghz->state_notifications = SubGhzNotificationStateRx;
                }
                idx -= deleted;
            }
        }
        if(subghz_history_add_to_history(
               history, decoder_base, &preset, subghz_txrx_get_air_time_ms(subghz->txrx))) {
            subghz->state_notifications = SubGhzNotificationStateRxDone;

            // With another screen open the menu is empty, on_enter lists this one with the others
            if(subghz_history_is_listed(history)) {
                FuriString* item_name = furi_string_alloc();
                FuriString* item_time = furi_string_alloc();
                subghz_history_get_text_item_menu(history, item_name, idx);
                subghz_history_get_time_item_menu(history, item_time, idx);
                subghz_view_receiver_add_item_to_menu(
                    subghz->subghz_receiver,
                    furi_string_get_cstr(item_name),
                    furi_string_get_cstr(item_time),
                    subghz_history_get_type_protocol(history, idx));
                furi_string_free(item_name);
                furi_string_free(item_time);
            }

            subghz_scene_receiver_update_statusbar(subghz);
            if(subghz_history_get_text_space_left(
                   subghz->history, NULL, SubGhzProtocolTypeStatic, ring)) {
                notification_message(subghz->notifications, &sequence_error);
            }
            subghz_rx_key_state_set(subghz, SubGhzRxKeyStateAddKey);
        } else if(subghz_history_is_full(history, decoder_base->protocol->type)) {
            // The bar is only redrawn after a signal lands, so warn from here too. Every
            // refused signal buzzes, not just the first, so a full history is felt. Still full
            // with the ring on means deleting could not free enough - the signal is lost just
            // the same, but the next one may well fit, so RX is left running
            if(!ring) {
                subghz->state_notifications = SubGhzNotificationStateIDLE;
            }
            subghz_scene_receiver_update_statusbar(subghz);
            notification_message(subghz->notifications, &sequence_error);
        }
        subghz_receiver_reset(receiver);

        furi_mutex_release(subghz->history_mutex);
    } else {
        // Bin RAW is recording the same signal and would list it. Only that decoder is reset, the
        // others may be halfway through a signal that is not ignored
        subghz_protocol_decoder_bin_raw_reset(
            subghz_receiver_search_decoder_base_by_name(receiver, SUBGHZ_PROTOCOL_BIN_RAW_NAME));
        // Otherwise a forgotten entry looks like broken reception
        subghz_view_receiver_show_ignored(subghz->subghz_receiver, decoder_base->protocol->name);
    }
}

void subghz_scene_receiver_on_enter(void* context) {
    SubGhz* subghz = context;
    SubGhzHistory* history = subghz->history;

    FuriString* item_name = furi_string_alloc();
    FuriString* item_time = furi_string_alloc();

    if(subghz_rx_key_state_get(subghz) == SubGhzRxKeyStateIDLE) {
        subghz_txrx_set_preset_internal(
            subghz->txrx,
            subghz->last_settings->frequency,
            subghz->last_settings->preset_index,
            subghz->last_settings->tx_power);

        subghz->filter = subghz->last_settings->filter;
        subghz_txrx_receiver_set_filter(subghz->txrx, subghz->filter);
        subghz->tx_power = subghz->last_settings->tx_power;

        subghz_rx_key_state_set(subghz, SubGhzRxKeyStateStart);
        subghz->idx_menu_chosen = 0;
    } else {
        // Opening an older signal in ReceiverInfo loads its captured frequency/preset into txrx;
        // restore the configured Read frequency and modulation when returning to the list
        SubGhzSetting* setting = subghz_txrx_get_setting(subghz->txrx);
        const char* preset_name =
            subghz_setting_get_preset_name(setting, subghz->last_settings->preset_index);
        uint8_t* preset_data =
            subghz_setting_get_preset_data(setting, subghz->last_settings->preset_index);
        size_t preset_data_size =
            subghz_setting_get_preset_data_size(setting, subghz->last_settings->preset_index);
        subghz_txrx_set_tx_power(preset_data, preset_data_size, subghz->tx_power);
        subghz_txrx_set_preset(
            subghz->txrx,
            preset_name,
            subghz->last_settings->frequency,
            preset_data,
            preset_data_size);
    }

    subghz_view_receiver_set_mode(subghz->subghz_receiver, SubGhzViewReceiverModeLive);

    // Load history to receiver. RX can still be running when this scene is returned to from
    // Info or Config, and the receive callback adds to both lists: a signal landing while
    // they are being matched up here would be listed twice, and every entry after it would
    // open the wrong signal
    furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
    subghz_view_receiver_reset(subghz->subghz_receiver);
    subghz_history_set_listed(history, true);
    for(uint16_t i = 0; i < subghz_history_get_item(history); i++) {
        furi_string_reset(item_name);
        furi_string_reset(item_time);
        subghz_history_get_text_item_menu(history, item_name, i);
        subghz_history_get_time_item_menu(history, item_time, i);
        subghz_view_receiver_add_item_to_menu(
            subghz->subghz_receiver,
            furi_string_get_cstr(item_name),
            furi_string_get_cstr(item_time),
            subghz_history_get_type_protocol(history, i));
        subghz_rx_key_state_set(subghz, SubGhzRxKeyStateAddKey);
    }
    // Under the same lock as the rebuild: the cursor goes back onto the signal that was
    // open, and only then does the index go back to following the cursor
    subghz_view_receiver_set_idx_menu(subghz->subghz_receiver, subghz->idx_menu_chosen);
    subghz->history_item_open = false;
    furi_mutex_release(subghz->history_mutex);
    furi_string_free(item_name);
    furi_string_free(item_time);

    subghz_view_receiver_set_callback(
        subghz->subghz_receiver, subghz_scene_receiver_callback, subghz);
    subghz_txrx_set_rx_callback(subghz->txrx, subghz_scene_add_to_history_callback, subghz);

    // Check if hopping was enabled
    if(subghz->last_settings->enable_hopping) {
        subghz_txrx_hopper_set_state(subghz->txrx, SubGhzHopperStateRunning);
    } else {
        subghz_txrx_hopper_set_state(subghz->txrx, SubGhzHopperStateOFF);
    }

    // Config can leave RX running, and its thread writes to the BinRAW buffer
    subghz_txrx_stop(subghz->txrx);
    // The status bar below puts it back to idle if the history is full
    subghz->state_notifications = SubGhzNotificationStateRx;

    //to use a universal decoder, we are looking for a link to it
    furi_check(
        subghz_txrx_load_decoder_by_name_protocol(subghz->txrx, SUBGHZ_PROTOCOL_BIN_RAW_NAME));
    SubGhzProtocolDecoderBinRAW* bin_raw =
        (SubGhzProtocolDecoderBinRAW*)subghz_txrx_get_decoder(subghz->txrx);
    if(READ_BIT(subghz->filter, SubGhzProtocolFlag_BinRAW)) {
        // Now, before new signals fill the heap
        if(!subghz_protocol_decoder_bin_raw_take_capture(bin_raw)) {
            // Without a note: RX turns Sound off when it finds the speaker busy
            notification_message(subghz->notifications, &sequence_blink_red_100);
            notification_message(subghz->notifications, &sequence_double_vibro);
        }
    } else if(!subghz->last_settings->delete_old_signals) {
        // With that setting on the heap stays full, and the buffer could not be taken again
        subghz_protocol_decoder_bin_raw_free_capture(bin_raw);
    }

    subghz_txrx_rx_start(subghz->txrx);

    //this scene is re-entered every time a scene on top of it is closed, and RX is
    //restarted from scratch above - drop whatever the decoders were in the middle of
    //when RX went down
    subghz_receiver_reset(subghz_txrx_get_receiver(subghz->txrx));

    // RX is running again by now, and the bar is worked out from the history
    furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
    subghz_scene_receiver_update_statusbar(subghz);
    furi_mutex_release(subghz->history_mutex);

    subghz_view_receiver_set_lock(subghz->subghz_receiver, subghz_is_locked(subghz));

    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdReceiver);
}

// The hold ends under history_mutex, or a signal landing before the delete would move the
// cursor off the held one
static void subghz_scene_receiver_delete_held(SubGhz* subghz) {
    furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
    if(subghz_view_receiver_take_held(subghz->subghz_receiver)) {
        // Only lift the idle a full history left behind: a signal that landed since the last
        // tick still waits on RxDone for its beep
        if(subghz->state_notifications == SubGhzNotificationStateIDLE) {
            subghz->state_notifications = SubGhzNotificationStateRx;
        }
        // Used for both lists: the history and the view have to lose the same entry
        subghz->idx_menu_chosen = subghz_view_receiver_get_idx_menu(subghz->subghz_receiver);

        subghz_view_receiver_disable_draw_callback(subghz->subghz_receiver);

        subghz_history_delete_item(subghz->history, subghz->idx_menu_chosen);
        subghz_view_receiver_delete_item(subghz->subghz_receiver, subghz->idx_menu_chosen);
        subghz_view_receiver_enable_draw_callback(subghz->subghz_receiver);

        subghz_scene_receiver_update_statusbar(subghz);
        subghz->idx_menu_chosen = subghz_view_receiver_get_idx_menu(subghz->subghz_receiver);
        if(subghz_history_get_last_index(subghz->history) == 0) {
            subghz_rx_key_state_set(subghz, SubGhzRxKeyStateStart);
        }
    }
    furi_mutex_release(subghz->history_mutex);
}

bool subghz_scene_receiver_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;
    if(event.type == SceneManagerEventTypeCustom) {
        furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
        // Save cursor position before going to any other dialog
        subghz->idx_menu_chosen = subghz_view_receiver_get_idx_menu(subghz->subghz_receiver);
        if(event.event == SubGhzCustomEventViewReceiverOK ||
           event.event == SubGhzCustomEventViewReceiverConfig ||
           event.event == SubGhzCustomEventViewReceiverIgnore) {
            // Config is here because it opens the ignore list at this signal.
            // The signal counts as open from now on, not from when the next scene is entered: one
            // landing in between moves the cursor off the last entry, and the index would follow.
            // Not opened at all if making room has just emptied the list
            subghz->history_item_open =
                (subghz->idx_menu_chosen < subghz_history_get_item(subghz->history));
        }
        furi_mutex_release(subghz->history_mutex);

        switch(event.event) {
        case SubGhzCustomEventViewReceiverBack:
            // Stop CC1101 Rx
            subghz->state_notifications = SubGhzNotificationStateIDLE;
            subghz_txrx_stop(subghz->txrx);
            subghz_txrx_hopper_set_state(subghz->txrx, SubGhzHopperStateOFF);
            subghz_txrx_set_rx_callback(subghz->txrx, NULL, subghz);

            if(subghz_rx_key_state_get(subghz) == SubGhzRxKeyStateAddKey) {
                subghz_rx_key_state_set(subghz, SubGhzRxKeyStateExit);
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneNeedSaving);
            } else {
                subghz_rx_key_state_set(subghz, SubGhzRxKeyStateIDLE);
                subghz_txrx_set_default_preset(subghz->txrx, subghz->last_settings->frequency);
                scene_manager_search_and_switch_to_previous_scene(
                    subghz->scene_manager, SubGhzSceneStart);
            }
            consumed = true;
            break;
        case SubGhzCustomEventViewReceiverOK:
            // Show file info, scene: receiver_info
            if(subghz->history_item_open) {
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReceiverInfo);
                dolphin_deed(DolphinDeedSubGhzReceiverInfo);
            }
            consumed = true;
            break;
        case SubGhzCustomEventViewReceiverConfig:
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReceiverConfig);
            consumed = true;
            break;
        case SubGhzCustomEventViewReceiverIgnore:
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneIgnoreList);
            consumed = true;
            break;
        case SubGhzCustomEventViewReceiverOffDisplay:
            notification_message(subghz->notifications, &sequence_display_backlight_off);
            consumed = true;
            break;
        case SubGhzCustomEventViewReceiverUnlock:
            subghz_unlock(subghz);
            consumed = true;
            break;
        default:
            break;
        }
    } else if(event.type == SceneManagerEventTypeTick) {
        //a module unplugged while this screen is up is noticed here or not at all
        bool redraw = subghz_txrx_radio_device_poll_active(subghz->txrx);

        if(subghz_txrx_hopper_get_state(subghz->txrx) != SubGhzHopperStateOFF) {
            subghz_txrx_hopper_update(subghz->txrx, subghz->last_settings->hopping_threshold);
            redraw = true;
        }
        if(redraw) {
            // Taken after the hop above, never around it: a hop restarts RX
            furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
            subghz_scene_receiver_update_statusbar(subghz);
            furi_mutex_release(subghz->history_mutex);
        }

        SubGhzThresholdRssiData ret_rssi = subghz_threshold_get_rssi_data(
            subghz->threshold_rssi, subghz_txrx_radio_device_get_rssi(subghz->txrx));

        subghz_receiver_rssi(subghz->subghz_receiver, ret_rssi.rssi);
        subghz_scene_receiver_delete_held(subghz);
        // Fed with BinRAW off, it would take the capture buffers
        if(READ_BIT(subghz->filter, SubGhzProtocolFlag_BinRAW)) {
            subghz_protocol_decoder_bin_raw_data_input_rssi(
                (SubGhzProtocolDecoderBinRAW*)subghz_txrx_get_decoder(subghz->txrx),
                ret_rssi.rssi);
        }

        switch(subghz->state_notifications) {
        case SubGhzNotificationStateRx:
            notification_message(subghz->notifications, &sequence_blink_cyan_10);
            break;
        case SubGhzNotificationStateRxDone:
            if(!subghz_is_locked(subghz)) {
                notification_message(subghz->notifications, &subghz_sequence_rx);
            } else {
                notification_message(subghz->notifications, &subghz_sequence_rx_locked);
            }
            subghz->state_notifications = SubGhzNotificationStateRx;
            break;
        default:
            break;
        }
    }
    return consumed;
}

void subghz_scene_receiver_on_exit(void* context) {
    UNUSED(context);
}
