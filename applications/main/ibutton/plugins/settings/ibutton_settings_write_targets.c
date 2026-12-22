#include "ibutton_settings_plugin.h"

#include <flipper_application/flipper_application.h>
#include <ibutton/ibutton_settings.h>

static struct {
    iButtonWriteTargetMask mask;
} page;

// Listed in this order, not the enum's, which saved masks pin: Arctic Bear sits with the RW1990s.
// It is not the order of the attempts either: RW057CM is above TM01x, yet tried after it.
static const iButtonWriteTarget ibutton_settings_write_targets_rows[] = {
    iButtonWriteTargetRW1990_1,
    iButtonWriteTargetRW1990_2,
    iButtonWriteTargetArcticBear,
    iButtonWriteTargetTM2004,
    iButtonWriteTargetRW057CM,
    iButtonWriteTargetTM01x,
};

// Sized by its rows, so a target appended without a row here fails the build.
_Static_assert(
    COUNT_OF(ibutton_settings_write_targets_rows) == iButtonWriteTargetMax,
    "List every write target on the settings page");

static void ibutton_settings_write_targets_changed(VariableItem* item) {
    iButtonWriteTarget target = (iButtonWriteTarget)(uintptr_t)variable_item_get_context(item);
    bool enabled = variable_item_get_current_value_index(item) != 0;

    variable_item_set_current_value_text(item, enabled ? "ON" : "OFF");

    if(enabled) {
        page.mask |= IBUTTON_WRITE_TARGET_BIT(target);
    } else {
        page.mask &= ~IBUTTON_WRITE_TARGET_BIT(target);
    }
}

// OK toggles the highlighted blank type, so the list is usable without discovering left/right.
static void ibutton_settings_write_targets_entered(void* context, uint32_t index) {
    VariableItem* item = variable_item_list_get(context, index);
    furi_check(item); // the list holds one row per target and nothing else

    variable_item_set_current_value_index(
        item, variable_item_get_current_value_index(item) ? 0 : 1);
    ibutton_settings_write_targets_changed(item);
}

static void ibutton_settings_write_targets_on_enter(VariableItemList* list) {
    page.mask = ibutton_settings_get_write_targets();

    for(size_t i = 0; i < COUNT_OF(ibutton_settings_write_targets_rows); i++) {
        const iButtonWriteTarget target = ibutton_settings_write_targets_rows[i];
        bool enabled = (page.mask & IBUTTON_WRITE_TARGET_BIT(target)) != 0;

        VariableItem* item = variable_item_list_add(
            list,
            ibutton_write_target_name(target),
            2,
            ibutton_settings_write_targets_changed,
            (void*)(uintptr_t)target);

        variable_item_set_current_value_index(item, enabled ? 1 : 0);
        variable_item_set_current_value_text(item, enabled ? "ON" : "OFF");
    }

    variable_item_list_set_enter_callback(list, ibutton_settings_write_targets_entered, list);
}

static bool ibutton_settings_write_targets_on_save(void) {
    // Once on the way out rather than on every keypress. Written even when nothing changed:
    // an unreadable file reads back as the defaults this page is already showing, so skipping
    // the save would leave it unreadable forever.
    return ibutton_settings_set_write_targets(page.mask);
}

static const iButtonSettingsPluginPage ibutton_settings_write_targets_page = {
    .on_enter = ibutton_settings_write_targets_on_enter,
    .on_save = ibutton_settings_write_targets_on_save,
};

static const iButtonSettingsPlugin ibutton_settings_plugin = {
    .write_targets = &ibutton_settings_write_targets_page,
};

static const FlipperAppPluginDescriptor ibutton_settings_plugin_descriptor = {
    .appid = IBUTTON_SETTINGS_PLUGIN_APP_ID,
    .ep_api_version = IBUTTON_SETTINGS_PLUGIN_API_VERSION,
    .entry_point = &ibutton_settings_plugin,
};

const FlipperAppPluginDescriptor* ibutton_settings_plugin_ep(void) {
    return &ibutton_settings_plugin_descriptor;
}
