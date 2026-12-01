#include "../clock_settings.h"

static void clock_settings_scene_alarm_list_callback(void* context, uint32_t index) {
    ClockSettings* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, index);
}

void clock_settings_scene_alarm_list_on_enter(void* context) {
    ClockSettings* app = context;
    Submenu* submenu = app->submenu;

    submenu_reset(submenu);
    submenu_set_header(submenu, "Alarms");

    // Labels must outlive the submenu items, keep them in a static buffer
    static char labels[CLOCK_ALARM_MAX][32];
    for(uint8_t i = 0; i < app->schedule.count; i++) {
        const ClockAlarm* alarm = &app->schedule.alarms[i];
        char days[8];
        clock_alarm_schedule_format_days(alarm->days, days, sizeof(days));
        snprintf(
            labels[i],
            sizeof(labels[i]),
            "%02u:%02u  %s  %s",
            alarm->hour,
            alarm->minute,
            days,
            alarm->enabled ? "On" : "Off");
        submenu_add_item(
            submenu,
            labels[i],
            ClockSettingsCustomEventAlarmSelectBase + i,
            clock_settings_scene_alarm_list_callback,
            app);
    }

    if(app->schedule.count < CLOCK_ALARM_MAX) {
        submenu_add_item(
            submenu,
            "+ Add alarm",
            ClockSettingsCustomEventAlarmAdd,
            clock_settings_scene_alarm_list_callback,
            app);
    }

    submenu_set_selected_item(
        submenu, scene_manager_get_scene_state(app->scene_manager, ClockSettingsSceneAlarmList));

    view_dispatcher_switch_to_view(app->view_dispatcher, ClockSettingsViewSubmenu);
}

bool clock_settings_scene_alarm_list_on_event(void* context, SceneManagerEvent event) {
    ClockSettings* app = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == ClockSettingsCustomEventAlarmAdd) {
            if(app->schedule.count < CLOCK_ALARM_MAX) {
                app->edit_index = app->schedule.count;
                app->schedule.alarms[app->edit_index] = (ClockAlarm){
                    .hour = 7,
                    .minute = 0,
                    .days = CLOCK_ALARM_DAYS_WORK,
                    .enabled = 1,
                };
                app->schedule.count++;
                scene_manager_set_scene_state(
                    app->scene_manager, ClockSettingsSceneAlarmList, event.event);
                scene_manager_next_scene(app->scene_manager, ClockSettingsSceneAlarmEdit);
            }
            consumed = true;
        } else if(event.event >= ClockSettingsCustomEventAlarmSelectBase) {
            uint32_t index = event.event - ClockSettingsCustomEventAlarmSelectBase;
            if(index < app->schedule.count) {
                app->edit_index = index;
                scene_manager_set_scene_state(
                    app->scene_manager, ClockSettingsSceneAlarmList, event.event);
                scene_manager_next_scene(app->scene_manager, ClockSettingsSceneAlarmEdit);
            }
            consumed = true;
        }
    }

    return consumed;
}

void clock_settings_scene_alarm_list_on_exit(void* context) {
    ClockSettings* app = context;
    submenu_reset(app->submenu);
}
