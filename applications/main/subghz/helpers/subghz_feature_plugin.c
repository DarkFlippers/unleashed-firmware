#include "subghz_feature_plugin.h"

#include "../subghz_i.h"
#include "../api/subghz_app_api_interface.h"

#include <loader/firmware_api/firmware_api.h>

#define TAG "SubGhzFeaturePlugin"

/** Every feature plugin resolves against the same two tables. Refcounted rather than owned by
 * whichever plugin loaded first, so it survives a second one being mapped alongside. */
static const ElfApiInterface* subghz_feature_plugin_resolver_acquire(SubGhz* subghz) {
    if(!subghz->api_resolver) {
        subghz->api_resolver = composite_api_resolver_alloc();
        composite_api_resolver_add(subghz->api_resolver, firmware_api_interface);
        composite_api_resolver_add(subghz->api_resolver, subghz_application_api_interface);
    }
    subghz->api_resolver_refs++;
    return composite_api_resolver_get(subghz->api_resolver);
}

static void subghz_feature_plugin_resolver_release(SubGhz* subghz) {
    furi_assert(subghz->api_resolver_refs);
    if(--subghz->api_resolver_refs == 0) {
        composite_api_resolver_free(subghz->api_resolver);
        subghz->api_resolver = NULL;
    }
}

const void* subghz_feature_plugin_load(
    SubGhz* subghz,
    PluginManager** manager,
    const char* app_id,
    const char* path) {
    furi_assert(!*manager);

    // Before anything else: a signal that lands meanwhile could move the cursor of Read, and take
    // the heap the plugin needs
    subghz_txrx_stop(subghz->txrx);

    // Mapping is an SD read, and the scene being entered has already reset the menu drawn behind
    // it. The loading view also swallows what is pressed at it, so a Back cannot leave the scene
    // before the exit event below does.
    view_dispatcher_show_loading(subghz->view_dispatcher);

    // On top of Read the heap is full of signals, and the send block makes room for the plugin. Only
    // now, because the loading view stays allocated and must not land in that room
    subghz_txrx_tx_block_drop();

    *manager = plugin_manager_alloc(
        app_id, SUBGHZ_FEATURE_PLUGIN_API_VERSION, subghz_feature_plugin_resolver_acquire(subghz));

    PluginManagerError error = plugin_manager_load_single(*manager, path);
    if(error == PluginManagerErrorNone) {
        return plugin_manager_get_ep(*manager, 0);
    }

    FURI_LOG_E(TAG, "Failed to load %s (error %d)", path, error);
    // Leave nothing half-built behind, so failure and success are the same contract.
    subghz_feature_plugin_unload(subghz, manager);

    // Off the loading view first: it swallows every key, Back included.
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdWidget);
    // Not the ShowError scene: its Back goes to the start scene, and from Read that would drop
    // every signal in the list
    dialog_message_show_storage_error(
        subghz->dialogs, "Can't load plugin.\nNo SD card,\nlow memory or\nold resources.");
    // Deferred, because going back inside on_enter would run the entering scene's own on_exit
    // first.
    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventSceneExit);
    return NULL;
}

void subghz_feature_plugin_unload(SubGhz* subghz, PluginManager** manager) {
    if(!*manager) {
        return;
    }
    plugin_manager_free(*manager);
    *manager = NULL;
    subghz_feature_plugin_resolver_release(subghz);
    subghz_txrx_tx_block_take_back();
}

bool subghz_feature_plugin_handle_exit(SubGhz* subghz, SceneManagerEvent event) {
    if(event.type != SceneManagerEventTypeCustom || event.event != SubGhzCustomEventSceneExit) {
        return false;
    }
    scene_manager_previous_scene(subghz->scene_manager);
    return true;
}
