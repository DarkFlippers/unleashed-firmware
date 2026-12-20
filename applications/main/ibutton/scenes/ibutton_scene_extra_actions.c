#include "../ibutton_i.h"

enum SubmenuIndex {
    SubmenuIndexTm01xErase,
};

void ibutton_scene_extra_actions_on_enter(void* context) {
    iButton* ibutton = context;
    Submenu* submenu = ibutton->submenu;

    submenu_add_item(
        submenu, "Erase TM01x", SubmenuIndexTm01xErase, ibutton_submenu_callback, ibutton);

    submenu_set_selected_item(
        submenu, scene_manager_get_scene_state(ibutton->scene_manager, iButtonSceneExtraActions));

    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewSubmenu);
}

bool ibutton_scene_extra_actions_on_event(void* context, SceneManagerEvent event) {
    iButton* ibutton = context;

    if(event.type != SceneManagerEventTypeCustom) return false;

    scene_manager_set_scene_state(ibutton->scene_manager, iButtonSceneExtraActions, event.event);
    if(event.event == SubmenuIndexTm01xErase) {
        scene_manager_next_scene(ibutton->scene_manager, iButtonSceneTm01xErase);
    }

    return true;
}

void ibutton_scene_extra_actions_on_exit(void* context) {
    iButton* ibutton = context;
    submenu_reset(ibutton->submenu);
}
