#pragma once

#include <furi_hal_rtc.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Multiple weekly alarms on top of the single RTC hardware alarm.
 *
 * The STM32 RTC has one wake-capable alarm (Alarm A, routed to PC13 which powers
 * the Flipper on). It can only match "time + one date / one weekday / any day".
 * We keep the full schedule in a file and program the hardware with the *next*
 * occurrence only, matching the exact day of month so it does not repeat daily.
 * The schedule is re-applied on boot and every time the alarm fires.
 */

#define CLOCK_ALARM_MAX 8

#define CLOCK_ALARM_DAY(weekday) (1u << ((weekday) - 1)) /* weekday: 1 = Monday .. 7 = Sunday */
#define CLOCK_ALARM_DAYS_ALL     (0x7Fu)
#define CLOCK_ALARM_DAYS_WORK    (0x1Fu)

typedef struct {
    uint8_t hour;
    uint8_t minute;
    uint8_t days; /* bit 0 = Monday .. bit 6 = Sunday */
    uint8_t enabled;
} ClockAlarm;

typedef struct {
    uint8_t count;
    ClockAlarm alarms[CLOCK_ALARM_MAX];
} ClockAlarmSchedule;

/** Load the saved schedule. Returns false (and an empty schedule) if none is saved. */
bool clock_alarm_schedule_load(ClockAlarmSchedule* schedule);

/** Load the saved schedule, or import the legacy single daily RTC alarm if none is saved. */
void clock_alarm_schedule_load_or_import(ClockAlarmSchedule* schedule);

bool clock_alarm_schedule_save(const ClockAlarmSchedule* schedule);

/** Find the first occurrence strictly after `now`. */
bool clock_alarm_schedule_get_next(
    const ClockAlarmSchedule* schedule,
    const DateTime* now,
    DateTime* next);

/** Program the RTC alarm with the next occurrence (or disable it).
 * @return true if the programmed alarm time had already passed when the RTC
 *         was written, i.e. the caller should ring now. */
bool clock_alarm_schedule_apply(const ClockAlarmSchedule* schedule);

/** "MTWTF--" style string, buffer must hold at least 8 bytes. */
void clock_alarm_schedule_format_days(uint8_t days, char* buffer, size_t size);

/** "Mon 06:30" / "Off" */
void clock_alarm_schedule_format_next(
    const ClockAlarmSchedule* schedule,
    char* buffer,
    size_t size);

void clock_alarm_schedule_remove(ClockAlarmSchedule* schedule, uint8_t index);
