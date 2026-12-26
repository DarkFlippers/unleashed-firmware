#include "../js_modules.h" // IWYU pragma: keep
#include <furi_hal_rtc.h>

static void js_rtc_get_timestamp(struct mjs* mjs) {
    mjs_return(mjs, mjs_mk_number(mjs, furi_hal_rtc_get_timestamp()));
}

static void js_rtc_get_date_time(struct mjs* mjs) {
    // The weekday stored in the RTC goes stale when the date is changed in Settings
    DateTime now;
    datetime_timestamp_to_datetime(furi_hal_rtc_get_timestamp(), &now);

    mjs_val_t date_time = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, date_time) {
        JS_FIELD("year", mjs_mk_number(mjs, now.year));
        JS_FIELD("month", mjs_mk_number(mjs, now.month));
        JS_FIELD("day", mjs_mk_number(mjs, now.day));
        JS_FIELD("weekday", mjs_mk_number(mjs, now.weekday));
        JS_FIELD("hour", mjs_mk_number(mjs, now.hour));
        JS_FIELD("minute", mjs_mk_number(mjs, now.minute));
        JS_FIELD("second", mjs_mk_number(mjs, now.second));
    }
    mjs_return(mjs, date_time);
}

static void* js_rtc_create(struct mjs* mjs, mjs_val_t* object, JsModules* modules) {
    UNUSED(modules);
    mjs_val_t rtc_obj = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, rtc_obj) {
        JS_FIELD("getTimestamp", MJS_MK_FN(js_rtc_get_timestamp));
        JS_FIELD("getDateTime", MJS_MK_FN(js_rtc_get_date_time));
    }
    *object = rtc_obj;
    return (void*)1;
}

static const JsModuleDescriptor js_rtc_desc = {
    "rtc",
    js_rtc_create,
    NULL,
    NULL,
};

static const FlipperAppPluginDescriptor plugin_descriptor = {
    .appid = PLUGIN_APP_ID,
    .ep_api_version = PLUGIN_API_VERSION,
    .entry_point = &js_rtc_desc,
};

const FlipperAppPluginDescriptor* js_rtc_ep(void) {
    return &plugin_descriptor;
}
