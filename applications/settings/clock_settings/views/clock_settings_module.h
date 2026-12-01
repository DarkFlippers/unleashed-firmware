#pragma once

#include <furi_hal.h>
#include <gui/view.h>

typedef struct ClockSettingsModule ClockSettingsModule;

typedef enum {
    ClockSettingsModuleEventNone,
    ClockSettingsModuleEventOpenAlarms,
    ClockSettingsModuleEventTimeChanged,
} ClockSettingsModuleEvent;

typedef void (*ClockSettingsModuleCallback)(ClockSettingsModuleEvent event, void* context);

ClockSettingsModule* clock_settings_module_alloc(FuriEventLoop* event_loop);

void clock_settings_module_free(ClockSettingsModule* instance);

View* clock_settings_module_get_view(ClockSettingsModule* instance);

void clock_settings_module_set_callback(
    ClockSettingsModule* instance,
    ClockSettingsModuleCallback callback,
    void* context);

/** Text shown on the alarm row, e.g. "Mon 06:30" or "Off" */
void clock_settings_module_set_next_alarm(ClockSettingsModule* instance, const char* text);
