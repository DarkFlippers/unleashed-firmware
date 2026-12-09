#include "../nfc_app_i.h"

enum SubmenuDebugIndex {
    SubmenuDebugIndexField,
    SubmenuDebugIndexApdu,
    SubmenuDebugIndexTrace,
};

static const char* const nfc_scene_debug_trace_labels[NfcTraceModeNum] = {
    [NfcTraceModeOff] = "Emulation Trace: Off",
    [NfcTraceModeOn] = "Emulation Trace: On",
    [NfcTraceModeOnReaderParity] = "Trace: On + Parity",
};

void nfc_scene_debug_submenu_callback(void* context, uint32_t index) {
    NfcApp* nfc = context;

    view_dispatcher_send_custom_event(nfc->view_dispatcher, index);
}

void nfc_scene_debug_on_enter(void* context) {
    NfcApp* nfc = context;
    Submenu* submenu = nfc->submenu;

    submenu_add_item(
        submenu, "Field", SubmenuDebugIndexField, nfc_scene_debug_submenu_callback, nfc);
    submenu_add_item(
        submenu,
        nfc_scene_debug_trace_labels[nfc->trace_mode],
        SubmenuDebugIndexTrace,
        nfc_scene_debug_submenu_callback,
        nfc);

    submenu_set_selected_item(
        submenu, scene_manager_get_scene_state(nfc->scene_manager, NfcSceneDebug));

    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewMenu);
}

bool nfc_scene_debug_on_event(void* context, SceneManagerEvent event) {
    NfcApp* nfc = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubmenuDebugIndexField) {
            scene_manager_set_scene_state(
                nfc->scene_manager, NfcSceneDebug, SubmenuDebugIndexField);
            scene_manager_next_scene(nfc->scene_manager, NfcSceneField);
            consumed = true;
        } else if(event.event == SubmenuDebugIndexTrace) {
            const NfcTraceMode mode = (nfc->trace_mode + 1) % NfcTraceModeNum;
            // Kept only once saved, so the label never shows a mode the next app run would lose
            if(nfc_trace_mode_save(mode)) nfc->trace_mode = mode;
            submenu_change_item_label(
                nfc->submenu,
                SubmenuDebugIndexTrace,
                nfc_scene_debug_trace_labels[nfc->trace_mode]);
            scene_manager_set_scene_state(
                nfc->scene_manager, NfcSceneDebug, SubmenuDebugIndexTrace);
            consumed = true;
        }
    }
    return consumed;
}

void nfc_scene_debug_on_exit(void* context) {
    NfcApp* nfc = context;

    submenu_reset(nfc->submenu);
}
