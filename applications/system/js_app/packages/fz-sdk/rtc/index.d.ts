/**
 * Module for reading the device clock
 *
 * The clock holds local time, as set in Settings > Clock & Alarm. The device does not
 * know its time zone.
 * @version Available with JS feature `rtc`
 * @module
 */

/**
 * Date and time
 * @version Available with JS feature `rtc`
 */
export declare interface DateTime {
    /** 2000 to 2099 */
    year: number;
    /** 1 to 12 */
    month: number;
    /** 1 to 31 */
    day: number;
    /** 1 (Monday) to 7 (Sunday) */
    weekday: number;
    /** 0 to 23 */
    hour: number;
    /** 0 to 59 */
    minute: number;
    /** 0 to 59 */
    second: number;
}

/**
 * @brief Returns the current date and time
 * @version Available with JS feature `rtc`
 */
export declare function getDateTime(): DateTime;

/**
 * @brief Returns the current local time as seconds since 1970-01-01 00:00:00
 * @note This is local time, so it differs from a UTC timestamp by the time zone
 *       offset
 * @version Available with JS feature `rtc`
 */
export declare function getTimestamp(): number;
