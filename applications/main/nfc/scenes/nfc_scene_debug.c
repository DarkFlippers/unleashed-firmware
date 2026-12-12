#include "../nfc_app_i.h"

enum VarItemListDebugIndex {
    VarItemListDebugIndexField,
    VarItemListDebugIndexTrace,
};

static const char* const nfc_scene_debug_trace_text[NfcTraceModeNum] = {
    [NfcTraceModeOff] = "OFF",
    [NfcTraceModeOn] = "ON",
    [NfcTraceModeOnReaderParity] = "+Parity",
};

static void nfc_scene_debug_enter_callback(void* context, uint32_t index) {
    NfcApp* nfc = context;

    view_dispatcher_send_custom_event(nfc->view_dispatcher, index);
}

static void nfc_scene_debug_trace_show(VariableItem* item, NfcTraceMode mode) {
    variable_item_set_current_value_index(item, mode);
    variable_item_set_current_value_text(item, nfc_scene_debug_trace_text[mode]);
}

static void nfc_scene_debug_trace_changed(VariableItem* item) {
    NfcApp* nfc = variable_item_get_context(item);

    const NfcTraceMode mode = variable_item_get_current_value_index(item);
    // The list shows only what the next app run will load: a failed save can leave the file cut
    if(nfc_trace_mode_save(mode)) {
        nfc->trace_mode = mode;
    } else {
        nfc->trace_mode = nfc_trace_mode_load();
    }
    nfc_scene_debug_trace_show(item, nfc->trace_mode);
}

void nfc_scene_debug_on_enter(void* context) {
    NfcApp* nfc = context;

    // Allocated on first use and freed with the app, never on exit: removing the current view
    // stops the view dispatcher
    if(!nfc->variable_item_list) {
        nfc->variable_item_list = variable_item_list_alloc();
        view_dispatcher_add_view(
            nfc->view_dispatcher,
            NfcViewVarItemList,
            variable_item_list_get_view(nfc->variable_item_list));
    }
    VariableItemList* list = nfc->variable_item_list;

    variable_item_list_add(list, "Field", 0, NULL, NULL);

    VariableItem* item = variable_item_list_add(
        list, "Emu Trace", NfcTraceModeNum, nfc_scene_debug_trace_changed, nfc);
    nfc_scene_debug_trace_show(item, nfc->trace_mode);

    variable_item_list_set_enter_callback(list, nfc_scene_debug_enter_callback, nfc);
    variable_item_list_set_selected_item(
        list, scene_manager_get_scene_state(nfc->scene_manager, NfcSceneDebug));

    view_dispatcher_switch_to_view(nfc->view_dispatcher, NfcViewVarItemList);
}

bool nfc_scene_debug_on_event(void* context, SceneManagerEvent event) {
    NfcApp* nfc = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom && event.event == VarItemListDebugIndexField) {
        scene_manager_next_scene(nfc->scene_manager, NfcSceneField);
        consumed = true;
    }
    return consumed;
}

void nfc_scene_debug_on_exit(void* context) {
    NfcApp* nfc = context;
    VariableItemList* list = nfc->variable_item_list;

    scene_manager_set_scene_state(
        nfc->scene_manager, NfcSceneDebug, variable_item_list_get_selected_item_index(list));
    variable_item_list_reset(list);
}
