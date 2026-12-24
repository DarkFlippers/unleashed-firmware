#include "subghz_add_manually_plugin.h"

#include "../subghz_i.h"
#include "subghz_feature_plugin.h"

#define SUBGHZ_ADD_MANUALLY_PLUGIN_PATH SUBGHZ_FEATURE_PLUGIN_DIR "subghz_add_manually.fal"

void subghz_add_manually_scene_on_enter(SubGhz* subghz, SubGhzAddManuallyScene scene) {
    if(!subghz->add_manually_plugin) {
        subghz->add_manually_plugin = subghz_feature_plugin_load(
            subghz,
            &subghz->add_manually_plugin_manager,
            SUBGHZ_ADD_MANUALLY_PLUGIN_APP_ID,
            SUBGHZ_ADD_MANUALLY_PLUGIN_PATH,
            "Add Manually is\nmissing or\noutdated. Update\nresources.");
        if(!subghz->add_manually_plugin) {
            return;
        }
    }

    subghz->add_manually_plugin->scene[scene].on_enter(subghz);
}

bool subghz_add_manually_scene_on_event(
    SubGhz* subghz,
    SubGhzAddManuallyScene scene,
    SceneManagerEvent event) {
    if(!subghz->add_manually_plugin) {
        return subghz_feature_plugin_handle_missing(subghz, event);
    }

    return subghz->add_manually_plugin->scene[scene].on_event(subghz, event);
}

void subghz_add_manually_scene_on_exit(SubGhz* subghz, SubGhzAddManuallyScene scene) {
    if(subghz->add_manually_plugin) {
        subghz->add_manually_plugin->scene[scene].on_exit(subghz);
    }
}

void subghz_add_manually_plugin_unload(SubGhz* subghz) {
    subghz->add_manually_plugin = NULL;
    subghz_feature_plugin_unload(subghz, &subghz->add_manually_plugin_manager);
}
