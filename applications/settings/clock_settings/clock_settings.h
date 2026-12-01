#pragma once

#include "scenes/clock_settings_scene.h"

#include <furi_hal_clock.h>
#include <furi_hal_pwm.h>

#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/scene_manager.h>
#include <gui/modules/submenu.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/submenu.h>
#include "views/clock_settings_module.h"
#include "clock_alarm_schedule.h"

typedef struct ClockSettings ClockSettings;

struct ClockSettings {
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    SceneManager* scene_manager;
    ClockSettingsModule* pwm_view;
    Submenu* submenu;
    VariableItemList* variable_item_list;

    ClockAlarmSchedule schedule;
    uint8_t edit_index;
};

typedef enum {
    ClockSettingsViewPwm,
    ClockSettingsViewSubmenu,
    ClockSettingsViewVariableItemList,
} ClockSettingsView;

typedef enum {
    ClockSettingsCustomEventNone,
    ClockSettingsCustomEventOpenAlarms,
    ClockSettingsCustomEventTimeChanged,
    ClockSettingsCustomEventAlarmDelete,
    ClockSettingsCustomEventAlarmAdd,
    ClockSettingsCustomEventAlarmSelectBase = 0x100,
} ClockSettingsCustomEvent;

/** Persist the schedule and program the RTC with the next occurrence */
void clock_settings_schedule_commit(ClockSettings* app);
