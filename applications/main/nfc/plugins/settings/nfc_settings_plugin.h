/** @file nfc_settings_plugin.h
 *
 * ABI between the app and the settings plugin (nfc_settings.fal).
 *
 * The page is only reachable from the Settings menu, so it is loaded on demand and unloaded on
 * the way out. The app owns the views and the scene; the page fills them in and persists its
 * own result.
 */
#pragma once

#include <gui/view_dispatcher.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/byte_input.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NFC_SETTINGS_PLUGIN_APP_ID "NfcSettingsPlugin"

/**
 * Plugin ABI version: bump it when a struct or callback here changes, so a stale .fal is refused.
 * The GUI modules' own types are covered by the firmware API version.
 */
#define NFC_SETTINGS_PLUGIN_API_VERSION 1

/**
 * The app's views a page may show. Valid until the page's scene exits, which resets every module
 * lent here before unloading the plugin: a module added here needs a reset there.
 */
typedef struct {
    ViewDispatcher* view_dispatcher;
    VariableItemList* list;
    uint32_t list_view_id;
    ByteInput* byte_input;
    uint32_t byte_input_view_id;
} NfcSettingsPluginHost;

typedef struct {
    /** Fill the list in and show it. */
    void (*on_enter)(const NfcSettingsPluginHost* host);

    /** Back was pressed. @return true if the page used it, e.g. to close an editor */
    bool (*on_back)(void);

    /**
     * Persist pending edits. Called when Back leaves the page, while it is still shown; other
     * exits drop the edits.
     *
     * @return false if the settings could not be saved: the page then shows what is in effect
     */
    bool (*on_save)(void);
} NfcSettingsPluginPage;

#ifdef __cplusplus
}
#endif
