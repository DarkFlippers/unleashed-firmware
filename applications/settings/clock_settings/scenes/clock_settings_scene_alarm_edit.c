#include "../clock_settings.h"

enum {
    AlarmEditItemEnabled,
    AlarmEditItemHour,
    AlarmEditItemMinute,
    AlarmEditItemMonday,
    AlarmEditItemSunday = AlarmEditItemMonday + 6,
    AlarmEditItemDelete,
};

static const char* const day_names[] =
    {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};

static ClockAlarm* clock_settings_scene_alarm_edit_alarm(ClockSettings* app) {
    furi_assert(app->edit_index < app->schedule.count);
    return &app->schedule.alarms[app->edit_index];
}

static void clock_settings_scene_alarm_edit_enabled_changed(VariableItem* item) {
    ClockSettings* app = variable_item_get_context(item);
    uint8_t index = variable_item_get_current_value_index(item);
    clock_settings_scene_alarm_edit_alarm(app)->enabled = index;
    variable_item_set_current_value_text(item, index ? "On" : "Off");
}

static void clock_settings_scene_alarm_edit_hour_changed(VariableItem* item) {
    ClockSettings* app = variable_item_get_context(item);
    uint8_t index = variable_item_get_current_value_index(item);
    clock_settings_scene_alarm_edit_alarm(app)->hour = index;
    char buffer[4];
    snprintf(buffer, sizeof(buffer), "%02u", index);
    variable_item_set_current_value_text(item, buffer);
}

static void clock_settings_scene_alarm_edit_minute_changed(VariableItem* item) {
    ClockSettings* app = variable_item_get_context(item);
    uint8_t index = variable_item_get_current_value_index(item);
    clock_settings_scene_alarm_edit_alarm(app)->minute = index;
    char buffer[4];
    snprintf(buffer, sizeof(buffer), "%02u", index);
    variable_item_set_current_value_text(item, buffer);
}

#define DAY_CALLBACK(n)                                                                \
    static void clock_settings_scene_alarm_edit_day##n##_changed(VariableItem* item) { \
        ClockSettings* app = variable_item_get_context(item);                          \
        uint8_t index = variable_item_get_current_value_index(item);                   \
        ClockAlarm* alarm = clock_settings_scene_alarm_edit_alarm(app);                \
        if(index) {                                                                    \
            alarm->days |= (1u << (n));                                                \
        } else {                                                                       \
            alarm->days &= ~(1u << (n));                                               \
        }                                                                              \
        variable_item_set_current_value_text(item, index ? "On" : "Off");              \
    }

DAY_CALLBACK(0)
DAY_CALLBACK(1)
DAY_CALLBACK(2)
DAY_CALLBACK(3)
DAY_CALLBACK(4)
DAY_CALLBACK(5)
DAY_CALLBACK(6)

static const VariableItemChangeCallback day_callbacks[] = {
    clock_settings_scene_alarm_edit_day0_changed,
    clock_settings_scene_alarm_edit_day1_changed,
    clock_settings_scene_alarm_edit_day2_changed,
    clock_settings_scene_alarm_edit_day3_changed,
    clock_settings_scene_alarm_edit_day4_changed,
    clock_settings_scene_alarm_edit_day5_changed,
    clock_settings_scene_alarm_edit_day6_changed,
};

static void clock_settings_scene_alarm_edit_enter_callback(void* context, uint32_t index) {
    ClockSettings* app = context;
    if(index == AlarmEditItemDelete) {
        view_dispatcher_send_custom_event(
            app->view_dispatcher, ClockSettingsCustomEventAlarmDelete);
    }
}

void clock_settings_scene_alarm_edit_on_enter(void* context) {
    ClockSettings* app = context;
    VariableItemList* list = app->variable_item_list;
    const ClockAlarm* alarm = clock_settings_scene_alarm_edit_alarm(app);
    VariableItem* item;
    char buffer[4];

    variable_item_list_reset(list);

    item = variable_item_list_add(
        list, "Alarm", 2, clock_settings_scene_alarm_edit_enabled_changed, app);
    variable_item_set_current_value_index(item, alarm->enabled ? 1 : 0);
    variable_item_set_current_value_text(item, alarm->enabled ? "On" : "Off");

    item = variable_item_list_add(
        list, "Hour", 24, clock_settings_scene_alarm_edit_hour_changed, app);
    variable_item_set_current_value_index(item, alarm->hour);
    snprintf(buffer, sizeof(buffer), "%02u", alarm->hour);
    variable_item_set_current_value_text(item, buffer);

    item = variable_item_list_add(
        list, "Minute", 60, clock_settings_scene_alarm_edit_minute_changed, app);
    variable_item_set_current_value_index(item, alarm->minute);
    snprintf(buffer, sizeof(buffer), "%02u", alarm->minute);
    variable_item_set_current_value_text(item, buffer);

    for(uint8_t day = 0; day < 7; day++) {
        bool on = alarm->days & (1u << day);
        item = variable_item_list_add(list, day_names[day], 2, day_callbacks[day], app);
        variable_item_set_current_value_index(item, on ? 1 : 0);
        variable_item_set_current_value_text(item, on ? "On" : "Off");
    }

    variable_item_list_add(list, "Delete alarm", 0, NULL, NULL);

    variable_item_list_set_enter_callback(
        list, clock_settings_scene_alarm_edit_enter_callback, app);
    variable_item_list_set_selected_item(list, 0);

    view_dispatcher_switch_to_view(app->view_dispatcher, ClockSettingsViewVariableItemList);
}

bool clock_settings_scene_alarm_edit_on_event(void* context, SceneManagerEvent event) {
    ClockSettings* app = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom &&
       event.event == ClockSettingsCustomEventAlarmDelete) {
        clock_alarm_schedule_remove(&app->schedule, app->edit_index);
        // Point the list cursor at the next alarm (or "+ Add alarm")
        scene_manager_set_scene_state(
            app->scene_manager,
            ClockSettingsSceneAlarmList,
            ClockSettingsCustomEventAlarmSelectBase + app->edit_index);
        if(app->edit_index >= app->schedule.count) {
            scene_manager_set_scene_state(
                app->scene_manager,
                ClockSettingsSceneAlarmList,
                app->schedule.count ?
                    ClockSettingsCustomEventAlarmSelectBase + app->schedule.count - 1 :
                    ClockSettingsCustomEventAlarmAdd);
        }
        scene_manager_previous_scene(app->scene_manager);
        consumed = true;
    }

    return consumed;
}

void clock_settings_scene_alarm_edit_on_exit(void* context) {
    ClockSettings* app = context;
    variable_item_list_reset(app->variable_item_list);

    // Save on every way out (Back or Delete) and arm the next occurrence
    clock_settings_schedule_commit(app);
}
