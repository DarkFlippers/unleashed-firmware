#include "hid_mouse_jiggler.h"
#include <gui/elements.h>
#include "../hid.h"

#include "hid_icons.h"

#define TAG "HidMouseJiggler"

struct HidMouseJiggler {
    View* view;
    Hid* hid;
    FuriTimer* timer;
};

typedef struct {
    bool connected;
    bool refused; // Connected, but the last move was not taken, like in a BIOS setup
    bool running;
    int interval_idx;
    int timer_idx;
    uint32_t start_tick;
    uint8_t counter;
} HidMouseJigglerModel;

const int intervals[6] = {500, 2000, 5000, 10000, 30000, 60000};
static const uint32_t auto_stop_minutes[] = {0, 15, 30, 60, 120, 240, 480, 720};

static void format_duration_minutes(FuriString* out, uint32_t minutes) {
    if(minutes == 0) {
        furi_string_cat(out, "Off");
    } else if(minutes < 60) {
        furi_string_cat_printf(out, "%lum", minutes);
    } else if(minutes % 60 == 0) {
        furi_string_cat_printf(out, "%luh", minutes / 60);
    } else {
        furi_string_cat_printf(out, "%luh%02lum", minutes / 60, minutes % 60);
    }
}

// Returns 0 when auto-stop is Off too, so check the setting first.
static uint32_t hid_mouse_jiggler_ticks_left(const HidMouseJigglerModel* model) {
    uint32_t total = furi_ms_to_ticks(auto_stop_minutes[model->timer_idx] * 60000U);
    uint32_t elapsed = furi_get_tick() - model->start_tick;
    return elapsed < total ? total - elapsed : 0;
}

static void hid_mouse_jiggler_draw_callback(Canvas* canvas, void* context) {
    furi_assert(context);
    HidMouseJigglerModel* model = context;

    // Header
#ifdef HID_TRANSPORT_BLE
    if(model->connected) {
        canvas_draw_icon(canvas, 0, 0, &I_Ble_connected_15x15);
    } else {
        canvas_draw_icon(canvas, 0, 0, &I_Ble_disconnected_15x15);
    }
#endif

    canvas_set_font(canvas, FontPrimary);
    elements_multiline_text_aligned(canvas, 27, 2, AlignLeft, AlignTop, "Mouse Jiggler");

    // Timeout
    elements_multiline_text(canvas, AlignLeft, 26, "Interval (ms):");
    canvas_set_font(canvas, FontSecondary);
    if(model->interval_idx != 0) canvas_draw_icon(canvas, 74, 19, &I_ButtonLeft_4x7);
    if(model->interval_idx != (int)COUNT_OF(intervals) - 1)
        canvas_draw_icon(canvas, 80, 19, &I_ButtonRight_4x7);
    FuriString* interval_str = furi_string_alloc_printf("%d", intervals[model->interval_idx]);
    elements_multiline_text(canvas, 91, 26, furi_string_get_cstr(interval_str));
    furi_string_free(interval_str);

    // Auto-stop timer
    FuriString* timer_str = furi_string_alloc();
    if(model->running && auto_stop_minutes[model->timer_idx] > 0) {
        uint32_t remaining_min =
            ROUND_UP_TO(hid_mouse_jiggler_ticks_left(model), furi_ms_to_ticks(60000U));
        furi_string_set(timer_str, "Left:");
        // 0 (which would print "Off") only until the tick that stops it
        format_duration_minutes(timer_str, MAX(remaining_min, 1U));
    } else {
        furi_string_set(timer_str, "Timer:");
        format_duration_minutes(timer_str, auto_stop_minutes[model->timer_idx]);
    }
    elements_multiline_text(canvas, AlignLeft, 36, furi_string_get_cstr(timer_str));
    furi_string_free(timer_str);
    if(!model->running) {
        if(model->timer_idx < (int)COUNT_OF(auto_stop_minutes) - 1)
            canvas_draw_icon(canvas, 48, 30, &I_ButtonUp_7x4);
        if(model->timer_idx > 0) canvas_draw_icon(canvas, 55, 30, &I_ButtonDown_7x4);
    }

    canvas_set_font(canvas, FontPrimary);
    if(model->running && (!model->connected || model->refused)) {
        elements_multiline_text(canvas, AlignLeft, 48, "Waiting for\nConnection...");
    } else {
        elements_multiline_text(canvas, AlignLeft, 48, "Press Start\nto jiggle");
    }
    canvas_set_font(canvas, FontSecondary);

    // Ok
    canvas_draw_icon(canvas, 63, 30, &I_Space_65x18);
    if(model->running) {
        elements_slightly_rounded_box(canvas, 66, 32, 60, 13);
        canvas_set_color(canvas, ColorWhite);
    }
    canvas_draw_icon(canvas, 74, 34, &I_Ok_btn_9x9);
    if(model->running) {
        elements_multiline_text_aligned(canvas, 91, 41, AlignLeft, AlignBottom, "Stop");
    } else {
        elements_multiline_text_aligned(canvas, 91, 41, AlignLeft, AlignBottom, "Start");
    }
    canvas_set_color(canvas, ColorBlack);

    // Back
    canvas_draw_icon(canvas, 74, 54, &I_Pin_back_arrow_10x8);
    elements_multiline_text_aligned(canvas, 91, 62, AlignLeft, AlignBottom, "Quit");
}

static void hid_mouse_jiggler_timer_callback(void* context) {
    furi_assert(context);
    HidMouseJiggler* hid_mouse_jiggler = context;
    Hid* hid = hid_mouse_jiggler->hid;
    bool running = false;
    bool countdown = false;
    uint8_t counter = 0;

    with_view_model(
        hid_mouse_jiggler->view,
        HidMouseJigglerModel * model,
        {
            countdown = model->running && auto_stop_minutes[model->timer_idx] > 0;
            if(countdown && hid_mouse_jiggler_ticks_left(model) == 0) {
                model->running = false;
                // Stop under the lock: an OK press then queues its restart after this stop.
                furi_timer_stop(hid_mouse_jiggler->timer);
            }
            running = model->running;
            counter = model->counter;
        },
        countdown);

    if(!running) return;

    // Check the link first: without it, USB vibrates and Bluetooth can still report success
    const bool connected = hid_hal_is_connected(hid);
    const bool sent =
        connected &&
        hid_hal_mouse_move(hid, (counter % 2 == 0) ? -MOUSE_MOVE_SHORT : MOUSE_MOVE_SHORT, 0);
    const bool refused = connected && !sent;
    bool changed = false;

    with_view_model(
        hid_mouse_jiggler->view,
        HidMouseJigglerModel * model,
        {
            changed = model->refused != refused;
            model->refused = refused;
            // Count only moves that went out, or the next one goes the same way as the last
            if(sent) model->counter++;
        },
        changed);
}

static void hid_mouse_jiggler_exit_callback(void* context) {
    furi_assert(context);
    HidMouseJiggler* hid_mouse_jiggler = context;
    // Clear running first: a tick already in flight then sends nothing.
    with_view_model(
        hid_mouse_jiggler->view, HidMouseJigglerModel * model, { model->running = false; }, false);
    furi_timer_stop(hid_mouse_jiggler->timer);
}

static bool hid_mouse_jiggler_input_callback(InputEvent* event, void* context) {
    furi_assert(context);
    HidMouseJiggler* hid_mouse_jiggler = context;

    bool consumed = false;
    bool ok_pressed = false;
    bool running = false;
    uint32_t timer_period = 0;

    with_view_model(
        hid_mouse_jiggler->view,
        HidMouseJigglerModel * model,
        {
            if(event->type == InputTypePress && event->key == InputKeyOk) {
                model->running = !model->running;
                model->refused = false;
                if(model->running) {
                    model->start_tick = furi_get_tick();
                }
                ok_pressed = true;
                running = model->running;
                timer_period = furi_ms_to_ticks(intervals[model->interval_idx]);
                consumed = true;
            }
            if(event->type == InputTypePress && event->key == InputKeyRight && !model->running &&
               model->interval_idx < (int)COUNT_OF(intervals) - 1) {
                model->interval_idx++;
                consumed = true;
            }
            if(event->type == InputTypePress && event->key == InputKeyLeft && !model->running &&
               model->interval_idx > 0) {
                model->interval_idx--;
                consumed = true;
            }
            if(event->type == InputTypePress && event->key == InputKeyUp && !model->running &&
               model->timer_idx < (int)COUNT_OF(auto_stop_minutes) - 1) {
                model->timer_idx++;
                consumed = true;
            }
            if(event->type == InputTypePress && event->key == InputKeyDown && !model->running &&
               model->timer_idx > 0) {
                model->timer_idx--;
                consumed = true;
            }
        },
        true);

    if(ok_pressed) {
        if(running) {
            furi_timer_start(hid_mouse_jiggler->timer, timer_period);
        } else {
            furi_timer_stop(hid_mouse_jiggler->timer);
        }
    }

    return consumed;
}

HidMouseJiggler* hid_mouse_jiggler_alloc(Hid* hid) {
    HidMouseJiggler* hid_mouse_jiggler = malloc(sizeof(HidMouseJiggler));

    hid_mouse_jiggler->view = view_alloc();
    view_set_context(hid_mouse_jiggler->view, hid_mouse_jiggler);
    view_allocate_model(
        hid_mouse_jiggler->view, ViewModelTypeLocking, sizeof(HidMouseJigglerModel));
    view_set_draw_callback(hid_mouse_jiggler->view, hid_mouse_jiggler_draw_callback);
    view_set_input_callback(hid_mouse_jiggler->view, hid_mouse_jiggler_input_callback);
    view_set_exit_callback(hid_mouse_jiggler->view, hid_mouse_jiggler_exit_callback);

    hid_mouse_jiggler->hid = hid;

    hid_mouse_jiggler->timer = furi_timer_alloc(
        hid_mouse_jiggler_timer_callback, FuriTimerTypePeriodic, hid_mouse_jiggler);

    with_view_model(
        hid_mouse_jiggler->view, HidMouseJigglerModel * model, { model->interval_idx = 2; }, true);

    return hid_mouse_jiggler;
}

void hid_mouse_jiggler_free(HidMouseJiggler* hid_mouse_jiggler) {
    furi_assert(hid_mouse_jiggler);

    furi_timer_stop(hid_mouse_jiggler->timer);
    furi_timer_free(hid_mouse_jiggler->timer);

    view_free(hid_mouse_jiggler->view);

    free(hid_mouse_jiggler);
}

View* hid_mouse_jiggler_get_view(HidMouseJiggler* hid_mouse_jiggler) {
    furi_assert(hid_mouse_jiggler);
    return hid_mouse_jiggler->view;
}

void hid_mouse_jiggler_set_connected_status(HidMouseJiggler* hid_mouse_jiggler, bool connected) {
    furi_assert(hid_mouse_jiggler);
    bool changed = false;
    with_view_model(
        hid_mouse_jiggler->view,
        HidMouseJigglerModel * model,
        {
            changed = model->connected != connected;
            if(changed) {
                model->connected = connected;
                model->refused = false;
            }
        },
        changed);
}
