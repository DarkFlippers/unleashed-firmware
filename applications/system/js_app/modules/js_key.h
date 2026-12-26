#pragma once

#include "../js_modules.h" // IWYU pragma: keep

// Common part of the `rfid`, `ibutton` and `nfc` modules

/** Workers report their results from their own thread, a module collects them as bits */
#define JS_KEY_EVENT(result) (1UL << (result))

/** Optional timeout argument in milliseconds, forever by default */
#define JS_KEY_TIMEOUT_ARG JS_VALUE_SIMPLE_W_DEFAULT(JsValueTypeInt32, int32_val, -1)

/** One argument, the path to a file */
extern const JsValueArguments js_key_path_args;

/** @returns `has_key`, with the JS error set if it is `false` */
bool js_key_check(struct mjs* mjs, bool has_key);

/**
 * @brief Waits until one of the bits in `mask` is set in `events`, the time is over
 *        or the script is stopped
 *
 * Look at `events` once the worker has stopped: it may report at the last moment.
 */
void js_key_wait(struct mjs* mjs, const volatile uint32_t* events, uint32_t mask, uint32_t timeout);

/**
 * @brief Copies exactly `size` bytes from a JS array of numbers or an ArrayBuffer
 * @returns `false` with the JS error set if the value does not fit
 */
bool js_key_parse_data(struct mjs* mjs, mjs_val_t value, uint8_t* data, size_t size);
