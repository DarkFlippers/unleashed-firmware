#include "js_key.h"

// How often a wait looks whether the user stopped the script
#define JS_KEY_WAIT_STEP_MS 100

void js_key_init(JsKey* key, JsModules* modules) {
    key->modules = modules;
    key->events = furi_event_flag_alloc();
    key->emulating = false;
}

void js_key_deinit(JsKey* key) {
    furi_event_flag_free(key->events);
}

bool js_key_check_idle(struct mjs* mjs, JsModules* modules) {
    static const char* const names[] = {"rfid", "ibutton"};

    for(size_t i = 0; i < COUNT_OF(names); i++) {
        const JsKey* module = js_module_get(modules, names[i]);
        if(module && module->emulating) {
            JS_ERROR_AND_RETURN_VAL(
                mjs, MJS_INTERNAL_ERROR, false, "Emulating, call %s.stop() first", names[i]);
        }
    }

    return true;
}

void js_key_wait(struct mjs* mjs, const JsKey* key, uint32_t events, uint32_t timeout) {
    const uint32_t start = furi_get_tick();
    uint32_t elapsed = 0;

    do {
        const uint32_t step = MIN(timeout - elapsed, (uint32_t)JS_KEY_WAIT_STEP_MS);
        const uint32_t flags =
            furi_event_flag_wait(key->events, events, FuriFlagWaitAny | FuriFlagNoClear, step);
        if(!(flags & FuriFlagError)) break;
        if(js_delay_with_flags(mjs, 0)) break;
        elapsed = furi_get_tick() - start;
    } while(elapsed < timeout);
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
