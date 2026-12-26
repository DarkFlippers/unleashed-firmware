#pragma once

#include "../js_modules.h" // IWYU pragma: keep

/**
 * @brief Common part of the `rfid` and `ibutton` modules
 *
 * It has to be the first member of their contexts: the modules look at each
 * other through it, because they share the hardware.
 */
typedef struct {
    JsModules* modules;
    FuriEventFlag* events; //<! What the worker reported, one bit per result
    bool emulating;
} JsKey;

#define JS_KEY_EVENT(result) (1UL << (result))
#define JS_KEY_ALL_EVENTS    0xFFFFFFUL

#define JS_KEY_NONE_ERROR "No key, call read(), load() or setKey() first"

/** Optional timeout argument in milliseconds, forever by default */
#define JS_KEY_TIMEOUT_ARG JS_VALUE_SIMPLE_W_DEFAULT(JsValueTypeInt32, int32_val, -1)

void js_key_init(JsKey* key, JsModules* modules);

void js_key_deinit(JsKey* key);

/**
 * @brief Checks that neither module is emulating
 *
 * To be called before starting anything else on the same timers, DMA channels
 * and pins: a second user of an interrupt crashes the device.
 * @returns `false` with the JS error set if one of them is
 */
bool js_key_check_idle(struct mjs* mjs, JsModules* modules);

/**
 * @brief Waits until the worker reports one of `events`, the time is over or
 *        the script is stopped
 *
 * Read `key->events` once the worker has stopped: it may report at the last
 * moment.
 */
void js_key_wait(struct mjs* mjs, const JsKey* key, uint32_t events, uint32_t timeout);

/**
 * @brief Copies exactly `size` bytes from a JS array of numbers or an ArrayBuffer
 * @returns `false` with the JS error set if the value does not fit
 */
bool js_key_parse_data(struct mjs* mjs, mjs_val_t value, uint8_t* data, size_t size);
