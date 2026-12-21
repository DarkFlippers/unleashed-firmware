#include "../ibutton_i.h"
#include "../plugins/extra/ibutton_extra_plugin.h"

#include <furi_hal_rtc.h>
#include <flipper_application/plugins/plugin_manager.h>
#include <loader/firmware_api/firmware_api.h>
#include <power/power_service/power.h>

#define TAG "iButtonTm01xErase"

#define IBUTTON_EXTRA_PLUGIN_PATH APP_ASSETS_PATH("plugins/ibutton_extra.fal")

// The erase code lives in the plugin, so it is only in RAM while this scene is up.
static PluginManager* extra_plugin_manager;
// Set while polling on the app's 100 ms tick until something answers
static const iButtonExtraPlugin* extra_plugin;
// A blank that did not erase is tried again for this long, as a TMD-5S resends the word. RTC
// seconds: the erase holds the tick interrupt off for milliseconds at a time.
#define TM01X_ERASE_RETRY_S 5U
static bool retrying;
static uint32_t retry_since;
// Some try in this window ended StillLocked: words and clears went out, whatever the last try says
static bool still_locked;
// A lifted blank ends the window this long after the last try that found a key, timed, as ticks
// run back to back after a long try: a cleared blank whose presence its check missed can look
// empty once
#define TM01X_ERASE_GONE_MS 300U
static uint32_t key_seen;

static void ibutton_scene_tm01x_erase_set_otg(bool enable) {
    // The key on the contacts is powered from 5 V, as in reading and writing
    Power* power = furi_record_open(RECORD_POWER);
    power_enable_otg(power, enable);
    furi_record_close(RECORD_POWER);
}

static void ibutton_scene_tm01x_erase_stop(iButton* ibutton) {
    if(!extra_plugin) return;
    extra_plugin = NULL;
    ibutton_scene_tm01x_erase_set_otg(false);
    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
}

static void ibutton_scene_tm01x_erase_popup_callback(void* context) {
    iButton* ibutton = context;
    view_dispatcher_send_custom_event(ibutton->view_dispatcher, iButtonCustomEventBack);
}

static void ibutton_scene_tm01x_erase_show_success(iButton* ibutton) {
    Popup* popup = ibutton->popup;

    popup_reset(popup);
    popup_set_icon(popup, 0, 9, &I_iButtonDolphinVerySuccess_92x55);
    popup_set_text(popup, "Successfully\nerased!", 90, 1, AlignCenter, AlignTop);
    popup_set_callback(popup, ibutton_scene_tm01x_erase_popup_callback);
    popup_set_context(popup, ibutton);
    popup_set_timeout(popup, 1500);
    popup_enable_timeout(popup);
    // The timeout starts on view enter; the Popup is already current, so switch to it again
    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewPopup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageSuccess);
    ibutton_notification_message(ibutton, iButtonNotificationMessageGreenOn);
}

static void
    ibutton_scene_tm01x_erase_set_error(Popup* popup, const char* header, const char* text) {
    popup_reset(popup);
    popup_set_icon(popup, 83, 22, &I_WarningDolphinFlip_45x42);
    popup_set_header(popup, header, 64, 3, AlignCenter, AlignTop);
    popup_set_text(popup, text, 3, 19, AlignLeft, AlignTop);
}

static void
    ibutton_scene_tm01x_erase_show_error(iButton* ibutton, const char* header, const char* text) {
    ibutton_scene_tm01x_erase_set_error(ibutton->popup, header, text);
    ibutton_notification_message(ibutton, iButtonNotificationMessageError);
    ibutton_notification_message(ibutton, iButtonNotificationMessageRedOn);
}

void ibutton_scene_tm01x_erase_on_enter(void* context) {
    iButton* ibutton = context;
    Popup* popup = ibutton->popup;

    // Mapping the plugin is an SD read and the menu behind us is already gone.
    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewLoading);

    extra_plugin = NULL;
    extra_plugin_manager = plugin_manager_alloc(
        IBUTTON_EXTRA_PLUGIN_APP_ID, IBUTTON_EXTRA_PLUGIN_API_VERSION, firmware_api_interface);

    PluginManagerError error =
        plugin_manager_load_single(extra_plugin_manager, IBUTTON_EXTRA_PLUGIN_PATH);
    if(error == PluginManagerErrorNone) {
        extra_plugin = plugin_manager_get_ep(extra_plugin_manager, 0);
        // Version match does not promise the action is there.
        if(extra_plugin && !extra_plugin->tm01x_erase) {
            FURI_LOG_E(TAG, "%s loaded but carries no erase", IBUTTON_EXTRA_PLUGIN_PATH);
            extra_plugin = NULL;
        }
    }

    // Reset first: the Popup is app-wide and other scenes leave an icon, a callback and a
    // timeout on it.
    popup_reset(popup);

    if(!extra_plugin) {
        FURI_LOG_E(TAG, "Failed to load %s (error %d)", IBUTTON_EXTRA_PLUGIN_PATH, error);
        plugin_manager_free(extra_plugin_manager);
        extra_plugin_manager = NULL;

        ibutton_scene_tm01x_erase_set_error(
            popup, "Error", "Erase TM01x\nmissing.\nUpdate the\nSD resources");
        view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewPopup);
        return;
    }

    popup_set_header(popup, "Erasing", 95, 26, AlignCenter, AlignBottom);
    popup_set_text(popup, "Connect blank\nwith pogo pins", 95, 30, AlignCenter, AlignTop);
    popup_set_icon(popup, 0, 10, &I_DolphinWait_59x54);
    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewPopup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageEmulateStart);

    ibutton_scene_tm01x_erase_set_otg(true);
    retrying = false;
    still_locked = false;
}

bool ibutton_scene_tm01x_erase_on_event(void* context, SceneManagerEvent event) {
    iButton* ibutton = context;

    if(event.type == SceneManagerEventTypeTick) {
        if(!extra_plugin) return true;

        const iButtonTm01xEraseResult result = extra_plugin->tm01x_erase();
        if(result == iButtonTm01xEraseResultNoKey) {
            // A blank lifted and pressed on again gets a new retry window. Only a try that found a
            // key opens one, so key_seen is always set by then.
            if(furi_get_tick() - key_seen >= furi_ms_to_ticks(TM01X_ERASE_GONE_MS)) {
                if(retrying) {
                    FURI_LOG_I(
                        TAG,
                        "No key for %ums%s: new window",
                        TM01X_ERASE_GONE_MS,
                        still_locked ? " after a clear" : "");
                    retrying = false;
                    still_locked = false;
                }
            }
            return true;
        }
        key_seen = furi_get_tick();
        if(result == iButtonTm01xEraseResultFailed ||
           result == iButtonTm01xEraseResultStillLocked) {
            if(!retrying) {
                retrying = true;
                retry_since = furi_hal_rtc_get_timestamp();
            }
            still_locked |= result == iButtonTm01xEraseResultStillLocked;
            if(furi_hal_rtc_get_timestamp() - retry_since < TM01X_ERASE_RETRY_S) return true;
        }

        ibutton_scene_tm01x_erase_stop(ibutton);
        // No default: a new result must get its own screen
        switch(result) {
        case iButtonTm01xEraseResultErased:
            ibutton_scene_tm01x_erase_show_success(ibutton);
            break;
        case iButtonTm01xEraseResultNotLocked:
            // After a clear in this window, a Dallas key is that clear, whose check missed it
            if(still_locked) {
                FURI_LOG_I(TAG, "Answers as Dallas after a clear in this window: erased");
                ibutton_scene_tm01x_erase_show_success(ibutton);
            } else {
                ibutton_scene_tm01x_erase_show_error(
                    ibutton, "Nothing to Erase", "This key\nalready answers\nas Dallas");
            }
            break;
        case iButtonTm01xEraseResultFailed:
        case iButtonTm01xEraseResultStillLocked:
            FURI_LOG_I(
                TAG,
                "Gave up at the end of the %us window: %s",
                TM01X_ERASE_RETRY_S,
                still_locked ? "clears went out" : "no word went out");
            ibutton_scene_tm01x_erase_show_error(
                ibutton,
                "Cannot Erase",
                still_locked ? "Not a TM01x\nblank, or it\ndid not unlock" :
                               "Could not\nread the\nkey's code");
            break;
        case iButtonTm01xEraseResultNoKey:
            // Handled above
            break;
        }
        return true;
    }

    if(event.type == SceneManagerEventTypeCustom && event.event == iButtonCustomEventBack) {
        scene_manager_previous_scene(ibutton->scene_manager);
        return true;
    }

    return false;
}

void ibutton_scene_tm01x_erase_on_exit(void* context) {
    iButton* ibutton = context;

    ibutton_scene_tm01x_erase_stop(ibutton);
    if(extra_plugin_manager) {
        plugin_manager_free(extra_plugin_manager);
        extra_plugin_manager = NULL;
    }

    popup_reset(ibutton->popup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageRedOff);
    ibutton_notification_message(ibutton, iButtonNotificationMessageGreenOff);
}
