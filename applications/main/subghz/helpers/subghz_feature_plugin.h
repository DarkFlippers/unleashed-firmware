/**
 * @file subghz_feature_plugin.h
 * @brief Shared loader for the Sub-GHz feature plugins - the parts of the app that ship as .fal
 *        files rather than being built into the firmware image.
 */
#pragma once

#include <flipper_application/plugins/plugin_manager.h>
#include <gui/scene_manager.h>
#include <storage/storage.h>

#include "../subghz.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Currently supported plugin API version, shared by every Sub-GHz feature plugin.
 *
 * Bump on any change to what a .fal compiles in from the app's headers and the loader cannot
 * check: the layout of a struct both sides touch, the value of an enum the plugin compiles in, or
 * the signature of an exported symbol - the API hash covers the name only, so a changed signature
 * still resolves and then miscalls. Dropping an export needs no bump; that one fails to resolve.
 */
#define SUBGHZ_FEATURE_PLUGIN_API_VERSION 9

/** Where the feature plugins live - fbt's default folder for this app's plugins, shared with the
 * radio device drivers, whose registry only loads radio_device_*.fal and skips the rest. */
#define SUBGHZ_FEATURE_PLUGIN_DIR EXT_PATH("apps_data/subghz/plugins/")

/**
 * @brief Map a feature plugin, with the loading animation up, and hand back its entry point.
 *
 * Stops RX and lends the send block to the plugin, until the next send, RX start or unload. Until
 * then allocate nothing that outlives the plugin: it can land in the block's place and keep it
 * out.
 *
 * On failure it shows an error and sends the event of subghz_feature_plugin_handle_exit(), which
 * the caller's scene must call from its on_event: without it the user is left on an empty screen.
 *
 * @return the plugin's exported interface, or NULL if the .fal could not be loaded - in which case
 *         nothing is left allocated.
 */
const void* subghz_feature_plugin_load(
    SubGhz* subghz,
    PluginManager** manager,
    const char* app_id,
    const char* path);

/** Unmap a feature plugin and take the send block back if there is room. A no-op if nothing is
 * mapped. */
void subghz_feature_plugin_unload(SubGhz* subghz, PluginManager** manager);

/** Go back a scene on SubGhzCustomEventSceneExit. True if it consumed the event. */
bool subghz_feature_plugin_handle_exit(SubGhz* subghz, SceneManagerEvent event);

#ifdef __cplusplus
}
#endif
