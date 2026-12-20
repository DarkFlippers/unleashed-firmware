#include "../ibutton_i.h"
#include "../plugins/extra/ibutton_extra_plugin.h"

#include <flipper_application/plugins/plugin_manager.h>
#include <loader/firmware_api/firmware_api.h>
#include <power/power_service/power.h>

#define TAG "iButtonTm01xErase"

#define IBUTTON_EXTRA_PLUGIN_PATH APP_ASSETS_PATH("plugins/ibutton_extra.fal")

#define IBUTTON_TM01X_ERASE_POLL_MS   100
#define IBUTTON_TM01X_ERASE_FLAG_STOP (1U << 0)

// The erase code lives in the plugin, so it is only in RAM while this scene is up.
static PluginManager* extra_plugin_manager;
static const iButtonExtraPlugin* extra_plugin;
static FuriThread* erase_thread;

static int32_t ibutton_scene_tm01x_erase_thread(void* context) {
    iButton* ibutton = context;

    iButtonTm01xEraseResult result;
    while((result = extra_plugin->tm01x_erase()) == iButtonTm01xEraseResultNoKey) {
        const uint32_t flags = furi_thread_flags_wait(
            IBUTTON_TM01X_ERASE_FLAG_STOP, FuriFlagWaitAny, IBUTTON_TM01X_ERASE_POLL_MS);
        if(flags == IBUTTON_TM01X_ERASE_FLAG_STOP) return 0;
    }

    iButtonCustomEvent event = iButtonCustomEventTm01xEraseFailed;
    if(result == iButtonTm01xEraseResultErased) {
        event = iButtonCustomEventTm01xErased;
    } else if(result == iButtonTm01xEraseResultNotLocked) {
        event = iButtonCustomEventTm01xNotLocked;
    }
    view_dispatcher_send_custom_event(ibutton->view_dispatcher, event);

    return 0;
}

static void ibutton_scene_tm01x_erase_popup_callback(void* context) {
    iButton* ibutton = context;
    view_dispatcher_send_custom_event(ibutton->view_dispatcher, iButtonCustomEventBack);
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

    // The key on the contacts is powered from 5 V, as in reading and writing
    Power* power = furi_record_open(RECORD_POWER);
    power_enable_otg(power, true);
    furi_record_close(RECORD_POWER);

    erase_thread =
        furi_thread_alloc_ex("iButtonTm01xErase", 2048, ibutton_scene_tm01x_erase_thread, ibutton);
    furi_thread_start(erase_thread);
}

bool ibutton_scene_tm01x_erase_on_event(void* context, SceneManagerEvent event) {
    iButton* ibutton = context;
    Popup* popup = ibutton->popup;

    if(event.type != SceneManagerEventTypeCustom) return false;

    if(event.event == iButtonCustomEventTm01xErased) {
        popup_reset(popup);
        popup_set_icon(popup, 0, 9, &I_iButtonDolphinVerySuccess_92x55);
        popup_set_text(popup, "Successfully\nerased!", 90, 1, AlignCenter, AlignTop);
        popup_set_callback(popup, ibutton_scene_tm01x_erase_popup_callback);
        popup_set_context(popup, ibutton);
        popup_set_timeout(popup, 1500);
        popup_enable_timeout(popup);

        ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
        ibutton_notification_message(ibutton, iButtonNotificationMessageSuccess);
        ibutton_notification_message(ibutton, iButtonNotificationMessageGreenOn);
    } else if(event.event == iButtonCustomEventTm01xNotLocked) {
        ibutton_scene_tm01x_erase_show_error(
            ibutton, "Nothing to Erase", "This key already\nanswers as Dallas");
    } else if(event.event == iButtonCustomEventTm01xEraseFailed) {
        ibutton_scene_tm01x_erase_show_error(
            ibutton, "Cannot Erase", "Not a TM01x blank,\nor it did not answer");
    } else if(event.event == iButtonCustomEventBack) {
        scene_manager_previous_scene(ibutton->scene_manager);
    } else {
        return false;
    }

    return true;
}

void ibutton_scene_tm01x_erase_on_exit(void* context) {
    iButton* ibutton = context;

    if(erase_thread) {
        furi_thread_flags_set(furi_thread_get_id(erase_thread), IBUTTON_TM01X_ERASE_FLAG_STOP);
        furi_thread_join(erase_thread);
        furi_thread_free(erase_thread);
        erase_thread = NULL;

        Power* power = furi_record_open(RECORD_POWER);
        power_enable_otg(power, false);
        furi_record_close(RECORD_POWER);
    }

    // Only after the thread: it runs code from the plugin
    extra_plugin = NULL;
    if(extra_plugin_manager) {
        plugin_manager_free(extra_plugin_manager);
        extra_plugin_manager = NULL;
    }

    popup_reset(ibutton->popup);

    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
    ibutton_notification_message(ibutton, iButtonNotificationMessageRedOff);
    ibutton_notification_message(ibutton, iButtonNotificationMessageGreenOff);
}
