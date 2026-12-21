#include "../ibutton_i.h"

#include <ibutton/ibutton_settings.h>

static bool ibutton_scene_write_to_custom_event(
    iButtonWorkerWriteResult result,
    iButtonCustomEvent* event) {
    switch(result) {
    case iButtonWorkerWriteOK:
        *event = iButtonCustomEventWorkerWriteOK;
        return true;
    case iButtonWorkerWriteSameKey:
        *event = iButtonCustomEventWorkerWriteSameKey;
        return true;
    case iButtonWorkerWriteNoDetect:
        *event = iButtonCustomEventWorkerWriteNoDetect;
        return true;
    case iButtonWorkerWriteCannotWrite:
        *event = iButtonCustomEventWorkerWriteCannotWrite;
        return true;
    case iButtonWorkerWriteStartTarget:
        *event = iButtonCustomEventWorkerWriteStartTarget;
        return true;
    case iButtonWorkerWriteNoEnabledTarget:
        *event = iButtonCustomEventWorkerWriteNoEnabledTarget;
        return true;
    }

    // No default above, so -Wswitch catches a result added in-tree. Reaching here means one
    // from a firmware newer than this .fap was built against: ignore it, never crash.
    FURI_LOG_E("iButton", "Unhandled write result %d", result);
    return false;
}

// Rebuilt rather than updated: widget elements cannot be changed in place.
static void ibutton_scene_write_draw(iButton* ibutton, const char* target) {
    Widget* widget = ibutton->widget;
    const char* proto =
        ibutton_protocols_get_name(ibutton->protocols, ibutton_key_get_protocol_id(ibutton->key));
    const char* source = furi_string_empty(ibutton->file_path) ? "Unsaved Key" : ibutton->key_name;

    if(target) {
        snprintf(
            ibutton->text_store, IBUTTON_TEXT_STORE_SIZE, "[%s]\n%s\n(%s)", proto, source, target);
    } else {
        snprintf(ibutton->text_store, IBUTTON_TEXT_STORE_SIZE, "[%s]\n%s", proto, source);
    }

    widget_reset(widget);
    widget_add_icon_element(widget, 3, 10, &I_iButtonKey_49x44);
    widget_add_text_box_element(
        widget, 52, 24, 75, 40, AlignCenter, AlignTop, ibutton->text_store, true);
    widget_add_string_multiline_element(
        widget,
        88,
        5,
        AlignCenter,
        AlignTop,
        FontPrimary,
        ibutton->write_mode == iButtonWriteModeCopy ? "Full Writing" : "Writing ID");
}

// Replaces the writing screen once the worker has given up, so it stays until the user
// backs out. The write blink is stopped here, not left to the caller: nothing is being
// written any more, and the red stays on until on_exit.
static void ibutton_scene_write_show_error(iButton* ibutton, const char* text) {
    widget_reset(ibutton->widget);
    widget_add_string_element(
        ibutton->widget, 64, 4, AlignCenter, AlignTop, FontPrimary, "Cannot Write");
    widget_add_text_box_element(
        ibutton->widget, 0, 20, 128, 44, AlignCenter, AlignTop, text, false);

    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
    ibutton_notification_message(ibutton, iButtonNotificationMessageError);
    ibutton_notification_message(ibutton, iButtonNotificationMessageRedOn);
}

static void ibutton_scene_write_callback(void* context, iButtonWorkerWriteResult result) {
    iButton* ibutton = context;
    iButtonCustomEvent event;
    if(ibutton_scene_write_to_custom_event(result, &event)) {
        view_dispatcher_send_custom_event(ibutton->view_dispatcher, event);
    }
}

void ibutton_scene_write_on_enter(void* context) {
    iButton* ibutton = context;
    furi_assert(ibutton->write_mode != iButtonWriteModeInvalid);

    iButtonKey* key = ibutton->key;
    iButtonWorker* worker = ibutton->worker;

    const iButtonWriteTargetMask enabled = ibutton_settings_get_write_targets();

    // Write ID only: write_copy rewrites the same chip and never consults write targets, so
    // an empty blank list must not block it. Knowable before the worker runs, so say it
    // rather than flashing up a writing screen the first tick would replace a second later.
    if(ibutton->write_mode == iButtonWriteModeId && enabled == 0) {
        ibutton_scene_write_show_error(ibutton, "No blanks enabled.\nEnable one in\nSettings");
        view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewWidget);
        return;
    }

    // The only type that can be tried is named up front: one that can rule the blank out is
    // never announced without a blank, and any other would show only once the first pass
    // starts, a second in.
    const iButtonWriteTargetMask candidates =
        enabled & ibutton_protocols_get_write_targets(ibutton->protocols, key);
    const bool sole = ibutton->write_mode == iButtonWriteModeId && candidates &&
                      !(candidates & (candidates - 1));
    ibutton_scene_write_draw(
        ibutton, sole ? ibutton_write_target_name(__builtin_ctz(candidates)) : NULL);
    // Blank types announced in the current pass, see the NoDetect event
    scene_manager_set_scene_state(ibutton->scene_manager, iButtonSceneWrite, 0);

    ibutton_worker_write_set_callback(worker, ibutton_scene_write_callback, ibutton);
    ibutton_worker_set_write_targets(worker, enabled);

    if(ibutton->write_mode == iButtonWriteModeId) {
        ibutton_worker_write_id_start(worker, key);
    } else if(ibutton->write_mode == iButtonWriteModeCopy) {
        ibutton_worker_write_copy_start(worker, key);
    }

    ibutton_notification_message(ibutton, iButtonNotificationMessageEmulateStart);
    view_dispatcher_switch_to_view(ibutton->view_dispatcher, iButtonViewWidget);
}

bool ibutton_scene_write_on_event(void* context, SceneManagerEvent event) {
    iButton* ibutton = context;
    SceneManager* scene_manager = ibutton->scene_manager;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        consumed = true;
        if((event.event == iButtonCustomEventWorkerWriteOK) ||
           (event.event == iButtonCustomEventWorkerWriteSameKey)) {
            scene_manager_next_scene(scene_manager, iButtonSceneWriteSuccess);
        } else if(event.event == iButtonCustomEventWorkerWriteNoDetect) {
            // A pass that announced several blank types gave up, so drop the last one -
            // leaving it up claims that type is being tried until the next tick a second later.
            // A pass that announced one type or none keeps it: that type is the only candidate
            // left, and an attempt with no blank fails at its first reset, so its name would
            // only flash.
            if(scene_manager_get_scene_state(scene_manager, iButtonSceneWrite) > 1) {
                ibutton_scene_write_draw(ibutton, NULL);
            }
            scene_manager_set_scene_state(scene_manager, iButtonSceneWrite, 0);
            ibutton_notification_message(ibutton, iButtonNotificationMessageEmulateBlink);
        } else if(event.event == iButtonCustomEventWorkerWriteCannotWrite) {
            // The reason comes from the protocol, as on the read error screen.
            FuriString* reason = furi_string_alloc();
            ibutton_protocols_render_error(ibutton->protocols, ibutton->key, reason);
            if(furi_string_empty(reason)) furi_string_set(reason, "This key cannot be written");
            ibutton_scene_write_show_error(ibutton, furi_string_get_cstr(reason));
            furi_string_free(reason);
        } else if(event.event == iButtonCustomEventWorkerWriteStartTarget) {
            scene_manager_set_scene_state(
                scene_manager,
                iButtonSceneWrite,
                scene_manager_get_scene_state(scene_manager, iButtonSceneWrite) + 1);
            ibutton_scene_write_draw(ibutton, ibutton_worker_get_write_chip_name(ibutton->worker));
        } else if(event.event == iButtonCustomEventWorkerWriteNoEnabledTarget) {
            ibutton_scene_write_show_error(ibutton, "No enabled blank\ncan write this key");
        }
    }

    return consumed;
}

void ibutton_scene_write_on_exit(void* context) {
    iButton* ibutton = context;
    ibutton->write_mode = iButtonWriteModeInvalid;

    ibutton_worker_stop(ibutton->worker);
    widget_reset(ibutton->widget);

    ibutton_notification_message(ibutton, iButtonNotificationMessageRedOff);
    ibutton_notification_message(ibutton, iButtonNotificationMessageBlinkStop);
}
