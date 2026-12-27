#include "js_key.h"

#include <furi_hal_rtc.h>

#define JS_KEY_WAIT_STEP_MS 50

static const JsValueDeclaration js_key_path_arg_list[] = {JS_VALUE_SIMPLE(JsValueTypeString)};
const JsValueArguments js_key_path_args = JS_VALUE_ARGS(js_key_path_arg_list);

bool js_key_check(struct mjs* mjs, bool has_key) {
    if(!has_key) {
        JS_ERROR_AND_RETURN_VAL(
            mjs, MJS_INTERNAL_ERROR, false, "Nothing is held: read or load something first");
    }
    return true;
}

void js_key_wait(struct mjs* mjs, const volatile uint32_t* events, uint32_t mask, uint32_t timeout) {
    const uint32_t start = furi_get_tick();
    // Writing an iButton masks interrupts so long that the tick loses about half of the time.
    // The clock is the second limit, up to two seconds late as it only counts full ones.
    const uint32_t clock_end = timeout == FuriWaitForever ?
                                   UINT32_MAX :
                                   furi_hal_rtc_get_timestamp() + ROUND_UP_TO(timeout, 1000);

    while(!(*events & mask)) {
        const uint32_t elapsed = furi_get_tick() - start;
        if(elapsed >= timeout || furi_hal_rtc_get_timestamp() > clock_end) break;
        if(js_delay_with_flags(mjs, MIN(timeout - elapsed, (uint32_t)JS_KEY_WAIT_STEP_MS))) break;
    }
}

bool js_key_parse_data(struct mjs* mjs, mjs_val_t value, uint8_t* data, size_t size) {
    const uint8_t* buffer = NULL;
    size_t length = 0;

    if(mjs_is_array(value)) {
        length = mjs_array_length(mjs, value);
    } else if(mjs_is_typed_array(value)) {
        if(mjs_is_data_view(value)) value = mjs_dataview_get_buf(mjs, value);
        buffer = (const uint8_t*)mjs_array_buf_get_ptr(mjs, value, &length);
    } else {
        JS_ERROR_AND_RETURN_VAL(
            mjs, MJS_BAD_ARGS_ERROR, false, "Data must be an array or an ArrayBuffer");
    }

    if(length != size) {
        JS_ERROR_AND_RETURN_VAL(
            mjs, MJS_BAD_ARGS_ERROR, false, "Data must be %zu bytes long", size);
    }

    if(buffer) {
        memcpy(data, buffer, size);
        return true;
    }

    for(size_t i = 0; i < size; i++) {
        const mjs_val_t item = mjs_array_get(mjs, value, i);
        const int32_t byte = mjs_is_number(item) ? mjs_get_int32(mjs, item) : -1;
        if(byte < 0 || byte > UINT8_MAX) {
            JS_ERROR_AND_RETURN_VAL(
                mjs, MJS_BAD_ARGS_ERROR, false, "Data must contain numbers from 0 to 255");
        }
        data[i] = byte;
    }
    return true;
}
