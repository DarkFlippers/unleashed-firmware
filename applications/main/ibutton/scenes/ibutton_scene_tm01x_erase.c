#include "../ibutton_i.h"
#include "../plugins/extra/ibutton_extra_plugin.h"

#include <flipper_application/plugins/plugin_manager.h>
#include <loader/firmware_api/firmware_api.h>
#include <power/power_service/power.h>

#define TAG "iButtonTm01xErase"

#define IBUTTON_EXTRA_PLUGIN_PATH APP_ASSETS_PATH("plugins/ibutton_extra.fal")

// The erase code lives in the plugin, so it is only in RAM while this scene is up.
static PluginManager* extra_plugin_manager;
static const iButtonExtraPlugin* extra_plugin;
// Polling on the app's 100 ms tick until something answers
static bool erasing;

static void ibutton_scene_tm01x_erase_set_otg(bool enable) {
    // The key on the contacts is powered from 5 V, as in reading and writing
    Power* power = furi_record_open(RECORD_POWER);
    power_enable_otg(power, enable);
    furi_record_close(RECORD_POWER);
}

static void ibutton_scene_tm01x_erase_stop(void) {
    if(!erasing) return;
    erasing = false;
    ibutton_scene_tm01x_erase_set_otg(false);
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
    // The timeout only starts when the view is entered, and it already is
    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewPopup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
    ibutton_notification_message(ibutton, iButtonNotificationMessageSuccess);
    ibutton_notification_message(ibutton, iButtonNotificationMessageGreenOn);
}

static void
    ibutton_scene_tm01x_erase_show_error(iButton* ibutton, const char* header, const char* text) {
    Popup* popup = ibutton->popup;

    popup_reset(popup);
    popup_set_header(popup, header, 64, 4, AlignCenter, AlignTop);
    popup_set_text(popup, text, 64, 20, AlignCenter, AlignTop);

    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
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

        popup_set_icon(popup, 83, 22, &I_WarningDolphinFlip_45x42);
        popup_set_header(popup, "Error", 64, 3, AlignCenter, AlignTop);
        popup_set_text(
            popup, "Erase TM01x\nmissing.\nUpdate the\nSD resources", 3, 19, AlignLeft, AlignTop);
        view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewPopup);
        return;
    }

    popup_set_header(popup, "Erasing", 95, 26, AlignCenter, AlignBottom);
    popup_set_text(popup, "Connect blank\nwith pogo pins", 95, 30, AlignCenter, AlignTop);
    popup_set_icon(popup, 0, 10, &I_DolphinWait_59x54);
    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewPopup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageEmulateStart);

    ibutton_scene_tm01x_erase_set_otg(true);
    erasing = true;
}

bool ibutton_scene_tm01x_erase_on_event(void* context, SceneManagerEvent event) {
    iButton* ibutton = context;

    if(event.type == SceneManagerEventTypeTick) {
        if(!erasing) return true;

        const iButtonTm01xEraseResult result = extra_plugin->tm01x_erase();
        if(result == iButtonTm01xEraseResultNoKey) return true;

        ibutton_scene_tm01x_erase_stop();
        if(result == iButtonTm01xEraseResultErased) {
            ibutton_scene_tm01x_erase_show_success(ibutton);
        } else if(result == iButtonTm01xEraseResultNotLocked) {
            ibutton_scene_tm01x_erase_show_error(
                ibutton, "Nothing to Erase", "This key already\nanswers as Dallas");
        } else {
            ibutton_scene_tm01x_erase_show_error(
                ibutton, "Cannot Erase", "Not a TM01x blank,\nor it did not answer");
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

    ibutton_scene_tm01x_erase_stop();
    if(extra_plugin_manager) {
        plugin_manager_free(extra_plugin_manager);
        extra_plugin_manager = NULL;
    }

    popup_reset(ibutton->popup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
    ibutton_notification_message(ibutton, iButtonNotificationMessageRedOff);
    ibutton_notification_message(ibutton, iButtonNotificationMessageGreenOff);
}
