#include "../clock_settings.h"
#include <furi_hal.h>

#define TAG "SceneStart"

static void
    clock_settings_scene_start_module_callback(ClockSettingsModuleEvent event, void* context) {
    ClockSettings* app = context;

    if(event == ClockSettingsModuleEventOpenAlarms) {
        view_dispatcher_send_custom_event(
            app->view_dispatcher, ClockSettingsCustomEventOpenAlarms);
    } else if(event == ClockSettingsModuleEventTimeChanged) {
        view_dispatcher_send_custom_event(
            app->view_dispatcher, ClockSettingsCustomEventTimeChanged);
    }
}

static void clock_settings_scene_start_update_next_alarm(ClockSettings* app) {
    char buffer[16];
    clock_alarm_schedule_format_next(&app->schedule, buffer, sizeof(buffer));
    clock_settings_module_set_next_alarm(app->pwm_view, buffer);
}

void clock_settings_scene_start_on_enter(void* context) {
    ClockSettings* app = context;

    clock_settings_module_set_callback(
        app->pwm_view, clock_settings_scene_start_module_callback, app);
    clock_settings_scene_start_update_next_alarm(app);

    view_dispatcher_switch_to_view(app->view_dispatcher, ClockSettingsViewPwm);
}

bool clock_settings_scene_start_on_event(void* context, SceneManagerEvent event) {
    ClockSettings* app = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == ClockSettingsCustomEventOpenAlarms) {
            scene_manager_next_scene(app->scene_manager, ClockSettingsSceneAlarmList);
            consumed = true;
        } else if(event.event == ClockSettingsCustomEventTimeChanged) {
            // RTC alarm matches a day of month, recompute it for the new date/time
            clock_alarm_schedule_apply(&app->schedule);
            clock_settings_scene_start_update_next_alarm(app);
            consumed = true;
        }
    }

    return consumed;
}

void clock_settings_scene_start_on_exit(void* context) {
    ClockSettings* app = context;
    clock_settings_module_set_callback(app->pwm_view, NULL, NULL);
}
