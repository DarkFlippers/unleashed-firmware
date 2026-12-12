#include "../nfc_app_i.h"
#include "../plugins/settings/nfc_settings_plugin.h"

#include <flipper_application/plugins/plugin_manager.h>
#include <loader/firmware_api/firmware_api.h>

#define TAG "NfcSettings"

#define NFC_SETTINGS_PLUGIN_PATH APP_ASSETS_PATH("plugins/nfc_settings.fal")

// The page itself lives in the plugin, so it is only in RAM while this scene is up
static PluginManager* settings_plugin_manager;
static const NfcSettingsPluginPage* settings_page;
static NfcSettingsPluginHost settings_host;

// The list outlives the plugin and variable_item_list_set_enter_callback() rejects NULL, so the
// page's callback is replaced with this one, in the app image, before the plugin is unloaded
static void nfc_scene_settings_enter_callback_none(void* context, uint32_t index) {
    UNUSED(context);
    UNUSED(index);
}

void nfc_scene_settings_on_enter(void* context) {
    NfcApp* nfc = context;

    // Mapping the plugin is an SD read. The loading view also drops input, so a Back pressed
    // during the read cannot pop the scene a failure is about to be reported on
    view_dispatcher_show_loading(nfc->view_dispatcher);

    settings_page = NULL;
    settings_plugin_manager = plugin_manager_alloc(
        NFC_SETTINGS_PLUGIN_APP_ID, NFC_SETTINGS_PLUGIN_API_VERSION, firmware_api_interface);

    const PluginManagerError error =
        plugin_manager_load_single(settings_plugin_manager, NFC_SETTINGS_PLUGIN_PATH);
    if(error == PluginManagerErrorNone) {
        settings_page = plugin_manager_get_ep(settings_plugin_manager, 0);
    }

    if(settings_page) {
        VariableItemList* list = nfc_get_variable_item_list(nfc);
        // Debug leaves its cursor where it was
        variable_item_list_set_selected_item(list, 0);
        settings_host = (NfcSettingsPluginHost){
            .view_dispatcher = nfc->view_dispatcher,
            .list = list,
            .list_view_id = NfcViewVarItemList,
            .byte_input = nfc->byte_input,
            .byte_input_view_id = NfcViewByteInput,
        };
        settings_page->on_enter(&settings_host);
        return;
    }

    FURI_LOG_E(TAG, "Failed to load %s (error %d)", NFC_SETTINGS_PLUGIN_PATH, error);
    plugin_manager_free(settings_plugin_manager);
    settings_plugin_manager = NULL;

    // Missing, corrupt and firmware-API-mismatched files all return LoaderError, so the code on
    // screen is only a hint for bug reports. Emulation still follows the settings file
    nfc_text_store_set(nfc, "Settings plugin\nfailed to load\nerror %d", error);
    popup_set_icon(nfc->popup, 83, 22, &I_WarningDolphinFlip_45x42);
    popup_set_header(nfc->popup, "Error", 64, 3, AlignCenter, AlignTop);
    popup_set_text(nfc->popup, nfc->text_store, 3, 19, AlignLeft, AlignTop);
    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewPopup);
}

bool nfc_scene_settings_on_event(void* context, SceneManagerEvent event) {
    NfcApp* nfc = context;
    bool consumed = false;

    // Saved here, not in on_exit: the scene is still current, so a failed save can keep it open
    if(event.type == SceneManagerEventTypeBack && settings_page) {
        consumed = settings_page->on_back();
        if(!consumed && !settings_page->on_save()) {
            dialog_message_show_storage_error(nfc->dialogs, "Cannot save\nsettings");
            // The page now shows what is in effect; the next Back leaves
            consumed = true;
        }
    }

    return consumed;
}

void nfc_scene_settings_on_exit(void* context) {
    NfcApp* nfc = context;

    if(nfc->variable_item_list) {
        // The items' labels and callbacks and the enter callback point into the plugin: reset()
        // drops the items, the enter callback is replaced by hand
        variable_item_list_reset(nfc->variable_item_list);
        variable_item_list_set_enter_callback(
            nfc->variable_item_list, nfc_scene_settings_enter_callback_none, NULL);
        variable_item_list_set_selected_item(nfc->variable_item_list, 0);
    }
    byte_input_set_result_callback(nfc->byte_input, NULL, NULL, NULL, NULL, 0);
    byte_input_set_header_text(nfc->byte_input, "");
    popup_reset(nfc->popup);

    settings_page = NULL;
    if(settings_plugin_manager) {
        plugin_manager_free(settings_plugin_manager);
        settings_plugin_manager = NULL;
    }
}
