/**
 * @file wheel_input.h
 * GUI: Big-digit wheel numeric input view module API
 */

#pragma once

#include <gui/view.h>
#include <furi/core/string.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Wheel input anonymous structure */
typedef struct WheelInput WheelInput;

/** Callback to be called on save (OK) button press */
typedef void (*WheelInputCallback)(void* context, int32_t value);

/** Optional validator callback for non-contiguous ranges or custom constraints.
 *
 * @param      value    Current value
 * @param      error    Optional 1-2 line error text (separated by '\n') shown when invalid
 * @param      context  Validator context
 *
 * @return     true if value is valid, false otherwise
 */
typedef bool (*WheelInputValidatorCallback)(int32_t value, FuriString* error, void* context);

/** Allocate and initialize wheel input.
 *
 * This module lets the user adjust a numeric value digit-by-digit using large number wheels.
 *
 * @return     WheelInput instance pointer
 */
WheelInput* wheel_input_alloc(void);

/** Deinitialize and free wheel input.
 *
 * @param      wheel_input  WheelInput instance
 */
void wheel_input_free(WheelInput* wheel_input);

/** Reset wheel input state (clears header, unit, callbacks, validator, and format).
 *
 * @param      wheel_input  WheelInput instance
 */
void wheel_input_reset(WheelInput* wheel_input);

/** Get wheel input view.
 *
 * @param      wheel_input  WheelInput instance
 *
 * @return     View instance that can be used for embedding
 */
View* wheel_input_get_view(WheelInput* wheel_input);

/** Set wheel input result callback and value bounds.
 *
 * @param      wheel_input       WheelInput instance
 * @param      callback          Save callback fn
 * @param      callback_context  Callback context
 * @param[in]  current_value     Initial value (clamped to [min_value, max_value])
 * @param[in]  min_value         Minimum allowed value (>= 0)
 * @param[in]  max_value         Maximum allowed value (>= min_value, <= 9999999)
 */
void wheel_input_set_result_callback(
    WheelInput* wheel_input,
    WheelInputCallback callback,
    void* callback_context,
    int32_t current_value,
    int32_t min_value,
    int32_t max_value);

/** Set display format for the digit wheels.
 *
 * Example: 433.920 MHz -> digit_count = 6, decimal_places = 3, unit = "MHz" (value in kHz).
 *
 * @param      wheel_input     WheelInput instance
 * @param[in]  digit_count     Total number of digits (1..7)
 * @param[in]  decimal_places  Digits after the decimal point (0..digit_count-1; 0 hides dot)
 * @param      unit            Optional unit label drawn to the right (or NULL/empty)
 */
void wheel_input_set_format(
    WheelInput* wheel_input,
    uint8_t digit_count,
    uint8_t decimal_places,
    const char* unit);

/** Set wheel input header text.
 *
 * @param      wheel_input  WheelInput instance
 * @param      text         Header text to be shown (copied internally)
 */
void wheel_input_set_header_text(WheelInput* wheel_input, const char* text);

/** Set optional validator callback evaluated on every value change and on Save.
 *
 * @param      wheel_input       WheelInput instance
 * @param      callback          Validator callback (or NULL to clear)
 * @param      callback_context  Validator context
 */
void wheel_input_set_validator(
    WheelInput* wheel_input,
    WheelInputValidatorCallback callback,
    void* callback_context);

#ifdef __cplusplus
}
#endif
