#include "../remote_analyzer_i.h"
#include "ra_icons.h"

static void ra_scene_save_success_popup_callback(void* context) {
    furi_assert(context);
    RemoteAnalyzer* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, RaCustomEventSaveSuccess);
}

void ra_scene_save_success_on_enter(void* context) {
    RemoteAnalyzer* app = context;

    Popup* popup = app->popup;
    popup_set_icon(popup, 36, 5, &I_DolphinSaved_92x58);
    popup_set_header(popup, "Saved", 15, 19, AlignLeft, AlignBottom);
    popup_set_timeout(popup, 1500);
    popup_set_context(popup, app);
    popup_set_callback(popup, ra_scene_save_success_popup_callback);
    popup_enable_timeout(popup);
    view_dispatcher_switch_to_view(app->view_dispatcher, RaViewIdPopup);
}

bool ra_scene_save_success_on_event(void* context, SceneManagerEvent event) {
    RemoteAnalyzer* app = context;

    if((event.type == SceneManagerEventTypeCustom && event.event == RaCustomEventSaveSuccess) ||
       event.type == SceneManagerEventTypeBack) {
        scene_manager_search_and_switch_to_previous_scene(app->scene_manager, RaSceneRead);
        return true;
    }
    return false;
}

void ra_scene_save_success_on_exit(void* context) {
    RemoteAnalyzer* app = context;
    popup_reset(app->popup);
}
