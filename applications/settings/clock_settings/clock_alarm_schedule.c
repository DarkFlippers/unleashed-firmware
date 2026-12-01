#include "clock_alarm_schedule.h"

#include <furi.h>
#include <furi_hal.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>
#include <datetime/datetime.h>

#include <stm32wbxx_ll_rtc.h>

#define CLOCK_ALARM_SCHEDULE_PATH    INT_PATH(".clock_alarms.settings")
#define CLOCK_ALARM_SCHEDULE_MAGIC   (0xA1)
#define CLOCK_ALARM_SCHEDULE_VERSION (1)

#define SECONDS_PER_DAY (60u * 60u * 24u)

static void clock_alarm_schedule_sanitize(ClockAlarmSchedule* schedule) {
    if(schedule->count > CLOCK_ALARM_MAX) schedule->count = CLOCK_ALARM_MAX;
    for(uint8_t i = 0; i < schedule->count; i++) {
        ClockAlarm* alarm = &schedule->alarms[i];
        alarm->hour %= 24;
        alarm->minute %= 60;
        alarm->days &= CLOCK_ALARM_DAYS_ALL;
        alarm->enabled = alarm->enabled ? 1 : 0;
    }
}

bool clock_alarm_schedule_load(ClockAlarmSchedule* schedule) {
    furi_check(schedule);

    bool loaded = saved_struct_load(
        CLOCK_ALARM_SCHEDULE_PATH,
        schedule,
        sizeof(ClockAlarmSchedule),
        CLOCK_ALARM_SCHEDULE_MAGIC,
        CLOCK_ALARM_SCHEDULE_VERSION);

    if(loaded) {
        clock_alarm_schedule_sanitize(schedule);
    } else {
        memset(schedule, 0, sizeof(ClockAlarmSchedule));
    }

    return loaded;
}

void clock_alarm_schedule_load_or_import(ClockAlarmSchedule* schedule) {
    if(clock_alarm_schedule_load(schedule)) return;

    // No saved schedule yet: import the legacy single daily alarm
    DateTime legacy;
    if(furi_hal_rtc_get_alarm(&legacy)) {
        schedule->count = 1;
        schedule->alarms[0] = (ClockAlarm){
            .hour = legacy.hour % 24,
            .minute = legacy.minute % 60,
            .days = CLOCK_ALARM_DAYS_ALL,
            .enabled = 1,
        };
    }

    // Persist right away: from now on the firmware reschedules from this file after every alarm
    clock_alarm_schedule_save(schedule);
}

bool clock_alarm_schedule_save(const ClockAlarmSchedule* schedule) {
    furi_check(schedule);
    return saved_struct_save(
        CLOCK_ALARM_SCHEDULE_PATH,
        schedule,
        sizeof(ClockAlarmSchedule),
        CLOCK_ALARM_SCHEDULE_MAGIC,
        CLOCK_ALARM_SCHEDULE_VERSION);
}

bool clock_alarm_schedule_get_next(
    const ClockAlarmSchedule* schedule,
    const DateTime* now,
    DateTime* next) {
    furi_check(schedule);
    furi_check(now);
    furi_check(next);

    DateTime now_copy = *now; // datetime API takes non-const pointers
    const uint32_t now_ts = datetime_datetime_to_timestamp(&now_copy);
    const uint32_t today_ts = now_ts - (now_ts % SECONDS_PER_DAY);

    // 0..7: today, the following six days and the same weekday next week
    for(uint32_t day = 0; day <= 7; day++) {
        const uint32_t day_ts = today_ts + day * SECONDS_PER_DAY;
        // 1970-01-01 was a Thursday; weekday 1 = Monday, same as datetime_timestamp_to_datetime
        const uint8_t weekday = ((day_ts / SECONDS_PER_DAY) + 3) % 7 + 1;

        bool found = false;
        uint32_t best_ts = 0;
        for(uint8_t i = 0; i < schedule->count; i++) {
            const ClockAlarm* alarm = &schedule->alarms[i];
            if(!alarm->enabled) continue;
            if(!(alarm->days & CLOCK_ALARM_DAY(weekday))) continue;

            const uint32_t ts = day_ts + alarm->hour * 3600u + alarm->minute * 60u;
            if(ts <= now_ts) continue;
            if(!found || ts < best_ts) {
                best_ts = ts;
                found = true;
            }
        }

        if(found) {
            datetime_timestamp_to_datetime(best_ts, next);
            return true;
        }
    }

    return false;
}

/* Like furi_hal_rtc_set_alarm(), but also matches the day of month so the alarm
 * fires once instead of every day. NULL disables the alarm. */
static void clock_alarm_schedule_rtc_program(const DateTime* datetime) {
    furi_check(!FURI_IS_IRQ_MODE());

    FURI_CRITICAL_ENTER();
    LL_RTC_DisableWriteProtection(RTC);

    LL_RTC_ALMA_Disable(RTC);
    LL_RTC_ClearFlag_ALRA(RTC);

    if(datetime) {
        // Alarm registers are writable once ALRAWF is set (a couple of RTCCLK cycles)
        for(uint32_t i = 0; i < 100000 && !LL_RTC_IsActiveFlag_ALRAW(RTC); i++) {
        }

        LL_RTC_ALMA_ConfigTime(
            RTC,
            LL_RTC_ALMA_TIME_FORMAT_AM,
            __LL_RTC_CONVERT_BIN2BCD(datetime->hour),
            __LL_RTC_CONVERT_BIN2BCD(datetime->minute),
            __LL_RTC_CONVERT_BIN2BCD(0));
        LL_RTC_ALMA_DisableWeekday(RTC);
        LL_RTC_ALMA_SetDay(RTC, __LL_RTC_CONVERT_BIN2BCD(datetime->day));
        LL_RTC_ALMA_SetMask(RTC, LL_RTC_ALMA_MASK_NONE);

        LL_RTC_ClearFlag_ALRA(RTC);
        LL_RTC_ALMA_Enable(RTC);
    }

    LL_RTC_EnableWriteProtection(RTC);
    FURI_CRITICAL_EXIT();
}

bool clock_alarm_schedule_apply(const ClockAlarmSchedule* schedule) {
    furi_check(schedule);

    DateTime now;
    furi_hal_rtc_get_datetime(&now);

    DateTime next;
    if(!clock_alarm_schedule_get_next(schedule, &now, &next)) {
        clock_alarm_schedule_rtc_program(NULL);
        return false;
    }

    clock_alarm_schedule_rtc_program(&next);

    // If the minute rolled over while we were busy, the RTC will not match until next month
    DateTime after;
    furi_hal_rtc_get_datetime(&after);
    return datetime_datetime_to_timestamp(&after) >= datetime_datetime_to_timestamp(&next);
}

void clock_alarm_schedule_format_days(uint8_t days, char* buffer, size_t size) {
    static const char letters[] = "MTWTFSS";
    furi_check(buffer);
    furi_check(size >= 8);
    for(uint8_t i = 0; i < 7; i++) {
        buffer[i] = (days & (1u << i)) ? letters[i] : '-';
    }
    buffer[7] = '\0';
}

void clock_alarm_schedule_format_next(
    const ClockAlarmSchedule* schedule,
    char* buffer,
    size_t size) {
    static const char* const weekdays[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

    DateTime now;
    furi_hal_rtc_get_datetime(&now);

    DateTime next;
    if(!clock_alarm_schedule_get_next(schedule, &now, &next)) {
        snprintf(buffer, size, "Off");
        return;
    }

    const uint8_t weekday = (next.weekday >= 1 && next.weekday <= 7) ? next.weekday : 1;
    snprintf(buffer, size, "%s %02u:%02u", weekdays[weekday - 1], next.hour, next.minute);
}

void clock_alarm_schedule_remove(ClockAlarmSchedule* schedule, uint8_t index) {
    furi_check(schedule);
    if(index >= schedule->count) return;
    for(uint8_t i = index; i + 1 < schedule->count; i++) {
        schedule->alarms[i] = schedule->alarms[i + 1];
    }
    schedule->count--;
    memset(&schedule->alarms[schedule->count], 0, sizeof(ClockAlarm));
}
