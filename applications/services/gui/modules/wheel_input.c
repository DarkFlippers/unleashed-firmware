#include "wheel_input.h"

#include <gui/elements.h>
#include <furi.h>
#include <assets_icons.h>

#define WHEEL_INPUT_MAX_DIGITS 7
#define WHEEL_INPUT_MAX_VALUE  9999999
#define WHEEL_INPUT_DIGIT_H    20
#define WHEEL_INPUT_DIGIT_Y    18

static const int32_t wheel_input_pow10[WHEEL_INPUT_MAX_DIGITS] = {
    1,
    10,
    100,
    1000,
    10000,
    100000,
    1000000,
};

struct WheelInput {
    View* view;
};

typedef struct {
    FuriString* header;
    FuriString* unit;
    FuriString* error_message;

    int32_t value;
    int32_t min_value;
    int32_t max_value;

    uint8_t digit_count;
    uint8_t decimal_places;
    uint8_t cursor;
    bool custom_format;
    bool valid;

    WheelInputCallback callback;
    void* callback_context;

    WheelInputValidatorCallback validator_callback;
    void* validator_context;
} WheelInputModel;

static uint8_t wheel_input_digits_for_value(int32_t max_value) {
    uint8_t digits = 1;
    int32_t v = max_value;
    while(v >= 10 && digits < WHEEL_INPUT_MAX_DIGITS) {
        v /= 10;
        digits++;
    }
    return digits;
}

static void wheel_input_validate(WheelInputModel* model) {
    furi_string_reset(model->error_message);
    if(model->value < model->min_value || model->value > model->max_value) {
        model->valid = false;
        furi_string_set_str(model->error_message, "Out of range");
        return;
    }
    if(model->validator_callback) {
        model->valid = model->validator_callback(
            model->value, model->error_message, model->validator_context);
    } else {
        model->valid = true;
    }
}

static void wheel_input_draw_line_fitted(Canvas* canvas, int32_t y, const char* text) {
    if(canvas_string_width(canvas, text) <= 124) {
        canvas_draw_str_aligned(canvas, 64, y, AlignCenter, AlignBottom, text);
    } else {
        FuriString* fitted = furi_string_alloc_set_str(text);
        elements_string_fit_width(canvas, fitted, 124);
        canvas_draw_str_aligned(
            canvas, 64, y, AlignCenter, AlignBottom, furi_string_get_cstr(fitted));
        furi_string_free(fitted);
    }
}

static void wheel_input_draw_error(Canvas* canvas, const char* err) {
    if(!err || err[0] == '\0') {
        err = "Invalid value";
    }
    canvas_set_font(canvas, FontSecondary);

    const char* nl = strchr(err, '\n');
    if(!nl) {
        wheel_input_draw_line_fitted(canvas, 59, err);
    } else {
        size_t len1 = (size_t)(nl - err);
        char line1[40];
        if(len1 >= sizeof(line1)) {
            len1 = sizeof(line1) - 1;
        }
        memcpy(line1, err, len1);
        line1[len1] = '\0';

        wheel_input_draw_line_fitted(canvas, 53, line1);
        wheel_input_draw_line_fitted(canvas, 63, nl + 1);
    }
}

static void wheel_input_draw_callback(Canvas* canvas, void* _model) {
    WheelInputModel* model = _model;
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);

    // Header
    if(!furi_string_empty(model->header)) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str_aligned(
            canvas, 64, 1, AlignCenter, AlignTop, furi_string_get_cstr(model->header));
    }

    const uint8_t count = model->digit_count;
    const bool has_dot = (model->decimal_places > 0 && model->decimal_places < count);
    const uint8_t dot_after = has_dot ? (count - model->decimal_places - 1) : 0xFF;

    const bool has_unit = !furi_string_empty(model->unit);
    uint16_t unit_w = 0;
    if(has_unit) {
        canvas_set_font(canvas, FontSecondary);
        unit_w = canvas_string_width(canvas, furi_string_get_cstr(model->unit));
    }

    // Compute centered layout for 1..7 digits + optional decimal dot + optional unit
    int32_t digit_w = 14;
    int32_t gap = 2;
    const int32_t dot_extra = has_dot ? 4 : 0;
    const int32_t unit_extra = has_unit ? (3 + unit_w) : 0;

    int32_t total_w = count * digit_w + (count - 1) * gap + dot_extra + unit_extra;
    if(total_w > 124) {
        gap = 1;
        total_w = count * digit_w + (count - 1) * gap + dot_extra + unit_extra;
    }
    if(total_w > 124) {
        digit_w = 13;
        total_w = count * digit_w + (count - 1) * gap + dot_extra + unit_extra;
    }

    int32_t x = (total_w < 128) ? ((128 - total_w) / 2) : 0;
    const int32_t y = WHEEL_INPUT_DIGIT_Y;

    // Extract decimal digits
    int32_t val = model->value;
    uint8_t digits[WHEEL_INPUT_MAX_DIGITS];
    for(int i = count - 1; i >= 0; i--) {
        digits[i] = (uint8_t)(val % 10);
        val /= 10;
    }

    char digit_str[2] = {0, 0};
    for(uint8_t i = 0; i < count; i++) {
        const bool selected = (i == model->cursor);

        canvas_set_color(canvas, ColorBlack);
        if(selected) {
            canvas_draw_icon(canvas, x + digit_w / 2 - 2, y - 5, &I_SmallArrowUp_3x5);
            canvas_draw_icon(
                canvas, x + digit_w / 2 - 2, y + WHEEL_INPUT_DIGIT_H + 2, &I_SmallArrowDown_3x5);
            canvas_draw_rbox(canvas, x, y, digit_w, WHEEL_INPUT_DIGIT_H, 1);
            canvas_set_color(canvas, ColorWhite);
        } else {
            canvas_draw_rframe(canvas, x, y, digit_w, WHEEL_INPUT_DIGIT_H, 1);
        }

        digit_str[0] = '0' + digits[i];
        canvas_set_font(canvas, FontBigNumbers);
        canvas_draw_str_aligned(
            canvas,
            x + digit_w / 2,
            y + WHEEL_INPUT_DIGIT_H / 2,
            AlignCenter,
            AlignCenter,
            digit_str);

        x += digit_w + gap;

        if(i == dot_after) {
            canvas_set_color(canvas, ColorBlack);
            canvas_draw_box(canvas, x, y + WHEEL_INPUT_DIGIT_H - 4, 2, 2);
            x += dot_extra;
        }
    }

    // Unit label
    if(has_unit) {
        canvas_set_color(canvas, ColorBlack);
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(
            canvas, x - gap + 3, y + WHEEL_INPUT_DIGIT_H - 2, furi_string_get_cstr(model->unit));
    }

    // Bottom Set button or validator error
    canvas_set_color(canvas, ColorBlack);
    if(model->valid) {
        elements_button_center(canvas, "Set");
    } else {
        wheel_input_draw_error(canvas, furi_string_get_cstr(model->error_message));
    }
}

static bool wheel_input_input_callback(InputEvent* event, void* context) {
    WheelInput* instance = context;
    furi_assert(instance);

    if(event->key == InputKeyBack) {
        return false;
    }

    bool consumed = false;
    WheelInputCallback done_cb = NULL;
    void* done_ctx = NULL;
    int32_t done_value = 0;

    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        with_view_model(
            instance->view,
            WheelInputModel * model,
            {
                switch(event->key) {
                case InputKeyLeft:
                    if(model->cursor > 0) {
                        model->cursor--;
                    }
                    consumed = true;
                    break;
                case InputKeyRight:
                    if(model->cursor + 1 < model->digit_count) {
                        model->cursor++;
                    }
                    consumed = true;
                    break;
                case InputKeyUp: {
                    const int32_t step = wheel_input_pow10[model->digit_count - 1 - model->cursor];
                    if(model->value <= model->max_value - step) {
                        model->value += step;
                    } else {
                        model->value = model->max_value;
                    }
                    wheel_input_validate(model);
                    consumed = true;
                    break;
                }
                case InputKeyDown: {
                    const int32_t step = wheel_input_pow10[model->digit_count - 1 - model->cursor];
                    if(model->value >= model->min_value + step) {
                        model->value -= step;
                    } else {
                        model->value = model->min_value;
                    }
                    wheel_input_validate(model);
                    consumed = true;
                    break;
                }
                case InputKeyOk:
                    if(event->type == InputTypeShort) {
                        wheel_input_validate(model);
                        if(model->valid) {
                            done_cb = model->callback;
                            done_ctx = model->callback_context;
                            done_value = model->value;
                        }
                        consumed = true;
                    }
                    break;
                default:
                    break;
                }
            },
            consumed);
    }

    if(done_cb) {
        done_cb(done_ctx, done_value);
    }

    return consumed;
}

WheelInput* wheel_input_alloc(void) {
    WheelInput* instance = malloc(sizeof(WheelInput));
    instance->view = view_alloc();
    view_set_context(instance->view, instance);
    view_allocate_model(instance->view, ViewModelTypeLocking, sizeof(WheelInputModel));
    view_set_draw_callback(instance->view, wheel_input_draw_callback);
    view_set_input_callback(instance->view, wheel_input_input_callback);

    with_view_model(
        instance->view,
        WheelInputModel * model,
        {
            model->header = furi_string_alloc();
            model->unit = furi_string_alloc();
            model->error_message = furi_string_alloc();
            model->value = 0;
            model->min_value = 0;
            model->max_value = 9999;
            model->digit_count = 4;
            model->decimal_places = 0;
            model->cursor = 0;
            model->custom_format = false;
            model->valid = true;
            model->callback = NULL;
            model->callback_context = NULL;
            model->validator_callback = NULL;
            model->validator_context = NULL;
        },
        false);

    return instance;
}

void wheel_input_free(WheelInput* wheel_input) {
    furi_check(wheel_input);
    with_view_model(
        wheel_input->view,
        WheelInputModel * model,
        {
            furi_string_free(model->header);
            furi_string_free(model->unit);
            furi_string_free(model->error_message);
        },
        false);
    view_free(wheel_input->view);
    free(wheel_input);
}

void wheel_input_reset(WheelInput* wheel_input) {
    furi_check(wheel_input);
    with_view_model(
        wheel_input->view,
        WheelInputModel * model,
        {
            furi_string_reset(model->header);
            furi_string_reset(model->unit);
            furi_string_reset(model->error_message);
            model->value = 0;
            model->min_value = 0;
            model->max_value = 9999;
            model->digit_count = 4;
            model->decimal_places = 0;
            model->cursor = 0;
            model->custom_format = false;
            model->valid = true;
            model->callback = NULL;
            model->callback_context = NULL;
            model->validator_callback = NULL;
            model->validator_context = NULL;
        },
        true);
}

View* wheel_input_get_view(WheelInput* wheel_input) {
    furi_check(wheel_input);
    return wheel_input->view;
}

void wheel_input_set_result_callback(
    WheelInput* wheel_input,
    WheelInputCallback callback,
    void* callback_context,
    int32_t current_value,
    int32_t min_value,
    int32_t max_value) {
    furi_check(wheel_input);

    if(min_value < 0) min_value = 0;
    if(min_value > WHEEL_INPUT_MAX_VALUE) min_value = WHEEL_INPUT_MAX_VALUE;
    if(max_value < min_value) max_value = min_value;
    if(max_value > WHEEL_INPUT_MAX_VALUE) max_value = WHEEL_INPUT_MAX_VALUE;
    if(current_value < min_value) current_value = min_value;
    if(current_value > max_value) current_value = max_value;

    with_view_model(
        wheel_input->view,
        WheelInputModel * model,
        {
            model->callback = callback;
            model->callback_context = callback_context;
            model->min_value = min_value;
            model->max_value = max_value;
            model->value = current_value;
            if(!model->custom_format) {
                model->digit_count = wheel_input_digits_for_value(max_value);
                model->decimal_places = 0;
            }
            model->cursor = 0;
            wheel_input_validate(model);
        },
        true);
}

void wheel_input_set_format(
    WheelInput* wheel_input,
    uint8_t digit_count,
    uint8_t decimal_places,
    const char* unit) {
    furi_check(wheel_input);

    if(digit_count < 1) digit_count = 1;
    if(digit_count > WHEEL_INPUT_MAX_DIGITS) digit_count = WHEEL_INPUT_MAX_DIGITS;
    if(decimal_places >= digit_count) decimal_places = digit_count - 1;

    with_view_model(
        wheel_input->view,
        WheelInputModel * model,
        {
            model->digit_count = digit_count;
            model->decimal_places = decimal_places;
            model->custom_format = true;
            if(unit) {
                furi_string_set_str(model->unit, unit);
            } else {
                furi_string_reset(model->unit);
            }
            if(model->cursor >= model->digit_count) {
                model->cursor = model->digit_count - 1;
            }
        },
        true);
}

void wheel_input_set_header_text(WheelInput* wheel_input, const char* text) {
    furi_check(wheel_input);
    with_view_model(
        wheel_input->view,
        WheelInputModel * model,
        {
            if(text) {
                furi_string_set_str(model->header, text);
            } else {
                furi_string_reset(model->header);
            }
        },
        true);
}

void wheel_input_set_validator(
    WheelInput* wheel_input,
    WheelInputValidatorCallback callback,
    void* callback_context) {
    furi_check(wheel_input);
    with_view_model(
        wheel_input->view,
        WheelInputModel * model,
        {
            model->validator_callback = callback;
            model->validator_context = callback_context;
            wheel_input_validate(model);
        },
        true);
}
