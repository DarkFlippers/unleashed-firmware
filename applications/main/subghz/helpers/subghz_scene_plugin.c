#include "subghz_scene_plugin.h"

#include "../subghz_i.h"
#include "subghz_feature_plugin.h"

static void subghz_scene_plugin_enter_stub(void* context, uint32_t index) {
    UNUSED(context);
    UNUSED(index);
}

// A scene plugin's on_enter() or on_event() can transition scenes (for example,
// signal_settings calls scene_manager_previous_scene() after saving a counter or
// button), which runs on_exit() synchronously while plugin code is still on the
// call stack. Unmapping the .fal inside on_exit() frees and zeroes its .text
// before the plugin frame returns, so defer the unload until it unwinds back here.
static PluginManager** subghz_scene_plugin_deferred_unload = NULL;

static void subghz_scene_plugin_on_enter(SubGhz* subghz, const char* name) {
    char path[sizeof(SUBGHZ_FEATURE_PLUGIN_DIR) + 32];
    snprintf(path, sizeof(path), SUBGHZ_FEATURE_PLUGIN_DIR "subghz_%s.fal", name);

    subghz->scene_plugin = subghz_feature_plugin_load(
        subghz,
        &subghz->scene_plugin_manager,
        SUBGHZ_SCENE_PLUGIN_APP_ID,
        path,
        "Can't load plugin.\nLow memory or\nold resources.");
    if(subghz->scene_plugin) {
        PluginManager* deferred = NULL;
        PluginManager** prev_deferred = subghz_scene_plugin_deferred_unload;
        subghz_scene_plugin_deferred_unload = &deferred;

        subghz->scene_plugin->on_enter(subghz);

        subghz_scene_plugin_deferred_unload = prev_deferred;
        if(deferred) {
            subghz_feature_plugin_unload(subghz, &deferred);
        }
    }
}

static bool subghz_scene_plugin_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    if(!subghz->scene_plugin) {
        return subghz_feature_plugin_handle_missing(subghz, event);
    }
    // Here rather than in the plugin, so that its memory is free before the previous scene enters
    if((event.type == SceneManagerEventTypeCustom) &&
       (event.event == SubGhzCustomEventSceneExit)) {
        return scene_manager_previous_scene(subghz->scene_manager);
    }

    PluginManager* deferred = NULL;
    PluginManager** prev_deferred = subghz_scene_plugin_deferred_unload;
    subghz_scene_plugin_deferred_unload = &deferred;

    bool consumed = subghz->scene_plugin->on_event(subghz, event);

    subghz_scene_plugin_deferred_unload = prev_deferred;
    if(deferred) {
        subghz_feature_plugin_unload(subghz, &deferred);
    }
    return consumed;
}

static void subghz_scene_plugin_on_exit(void* context) {
    SubGhz* subghz = context;
    if(subghz->scene_plugin) {
        subghz->scene_plugin->on_exit(subghz);
        subghz->scene_plugin = NULL;
        // The list keeps its enter callback after a reset, and it points into the image about to
        // be unmapped. NULL is not allowed, so a stub replaces it.
        variable_item_list_set_enter_callback(
            subghz->variable_item_list, subghz_scene_plugin_enter_stub, NULL);
        wheel_input_reset(subghz->wheel_input);
    }
    if(subghz_scene_plugin_deferred_unload && !*subghz_scene_plugin_deferred_unload) {
        *subghz_scene_plugin_deferred_unload = subghz->scene_plugin_manager;
        subghz->scene_plugin_manager = NULL;
    } else {
        subghz_feature_plugin_unload(subghz, &subghz->scene_plugin_manager);
    }
    subghz_txrx_tx_block_take_back();
}

// Scene subghz_scene_<name> forwarded to subghz_<name>.fal. Only on_enter differs per scene, so
// the scene table takes the shared event and exit handlers directly.
#define SUBGHZ_SCENE_PLUGIN(name)                        \
    SUBGHZ_SCENE_PLUGIN_HANDLERS(name)                   \
    void subghz_scene_##name##_on_enter(void* context) { \
        subghz_scene_plugin_on_enter(context, #name);    \
    }
#define SUBGHZ_SCENE_PLUGIN_HANDLERS(name)                                      \
    bool subghz_scene_##name##_on_event(void* context, SceneManagerEvent event) \
        __attribute__((alias("subghz_scene_plugin_on_event")));                 \
    void subghz_scene_##name##_on_exit(void* context)                           \
        __attribute__((alias("subghz_scene_plugin_on_exit")));

SUBGHZ_SCENE_PLUGIN(signal_settings)
SUBGHZ_SCENE_PLUGIN(radio_settings)
SUBGHZ_SCENE_PLUGIN_HANDLERS(ignore_list)

void subghz_scene_ignore_list_on_enter(void* context) {
    SubGhz* subghz = context;
    // On top of Read the heap is full of signals: the send block makes room for the plugin, and
    // RX stops so that no signal takes it first
    subghz_txrx_stop(subghz->txrx);
    // The loading view stays allocated, so it must not land in that room
    view_dispatcher_show_loading(subghz->view_dispatcher);
    subghz_txrx_tx_block_drop();
    subghz_scene_plugin_on_enter(subghz, "ignore_list");
}
