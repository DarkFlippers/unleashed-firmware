#include "nfc_settings_plugin.h"
#include "../../helpers/mf_classic_nonce_setting.h"

#include <flipper_application/flipper_application.h>
#include <bit_lib/bit_lib.h>

enum {
    NfcSettingsItemNonceMode,
    NfcSettingsItemStaticNonce,
};

static struct {
    const NfcSettingsPluginHost* host;
    MfClassicNonceSetting setting;
    MfClassicNonceSetting saved;
    uint8_t nonce_bytes[sizeof(uint32_t)];
    bool editing;
} page;

static void nfc_settings_show_static_nonce(void) {
    char text[sizeof(uint32_t) * 2 + 1];
    snprintf(text, sizeof(text), "%08lX", page.setting.static_nonce);
    variable_item_set_current_value_text(
        variable_item_list_get(page.host->list, NfcSettingsItemStaticNonce), text);
}

static void nfc_settings_show_nonce_mode(VariableItem* item) {
    variable_item_set_current_value_index(item, page.setting.mode);
    variable_item_set_current_value_text(
        item, mf_classic_nonce_setting_mode_name(page.setting.mode));
}

static void nfc_settings_nonce_mode_changed(VariableItem* item) {
    page.setting.mode = variable_item_get_current_value_index(item);
    nfc_settings_show_nonce_mode(item);
}

static void nfc_settings_close_editor(void) {
    page.editing = false;
    view_dispatcher_switch_to_view(page.host->view_dispatcher, page.host->list_view_id);
}

static void nfc_settings_static_nonce_entered(void* context) {
    UNUSED(context);
    page.setting.static_nonce = bit_lib_bytes_to_num_be(page.nonce_bytes, sizeof(uint32_t));
    nfc_settings_show_static_nonce();
    nfc_settings_close_editor();
}

static void nfc_settings_item_entered(void* context, uint32_t index) {
    UNUSED(context);
    if(index != NfcSettingsItemStaticNonce) return;

    bit_lib_num_to_bytes_be(page.setting.static_nonce, sizeof(uint32_t), page.nonce_bytes);
    byte_input_set_header_text(page.host->byte_input, "Static nonce (nT)");
    byte_input_set_result_callback(
        page.host->byte_input,
        nfc_settings_static_nonce_entered,
        NULL,
        NULL,
        page.nonce_bytes,
        sizeof(page.nonce_bytes));
    page.editing = true;
    view_dispatcher_switch_to_view(page.host->view_dispatcher, page.host->byte_input_view_id);
}

static void nfc_settings_on_enter(const NfcSettingsPluginHost* host) {
    page.host = host;
    page.editing = false;
    mf_classic_nonce_setting_load(&page.setting);
    page.saved = page.setting;

    VariableItem* item = variable_item_list_add(
        host->list,
        "MFC Nonce",
        MfClassicListenerNonceModeNum,
        nfc_settings_nonce_mode_changed,
        NULL);
    nfc_settings_show_nonce_mode(item);

    variable_item_list_add(host->list, "Static Nonce", 1, NULL, NULL);
    nfc_settings_show_static_nonce();

    variable_item_list_set_enter_callback(host->list, nfc_settings_item_entered, NULL);
    view_dispatcher_switch_to_view(host->view_dispatcher, host->list_view_id);
}

static bool nfc_settings_on_back(void) {
    // Back in the editor drops the edit
    if(!page.editing) return false;
    nfc_settings_close_editor();
    return true;
}

static bool nfc_settings_on_save(void) {
    // Only when something changed: the whole file is rewritten each time
    if(page.setting.mode == page.saved.mode &&
       page.setting.static_nonce == page.saved.static_nonce) {
        return true;
    }
    if(mf_classic_nonce_setting_save(&page.setting)) return true;

    // A failed save can leave the file cut: show what emulation will use now
    mf_classic_nonce_setting_load(&page.setting);
    page.saved = page.setting;
    nfc_settings_show_nonce_mode(
        variable_item_list_get(page.host->list, NfcSettingsItemNonceMode));
    nfc_settings_show_static_nonce();
    return false;
}

static const NfcSettingsPluginPage nfc_settings_page = {
    .on_enter = nfc_settings_on_enter,
    .on_back = nfc_settings_on_back,
    .on_save = nfc_settings_on_save,
};

static const FlipperAppPluginDescriptor nfc_settings_plugin_descriptor = {
    .appid = NFC_SETTINGS_PLUGIN_APP_ID,
    .ep_api_version = NFC_SETTINGS_PLUGIN_API_VERSION,
    .entry_point = &nfc_settings_page,
};

const FlipperAppPluginDescriptor* nfc_settings_plugin_ep(void) {
    return &nfc_settings_plugin_descriptor;
}
