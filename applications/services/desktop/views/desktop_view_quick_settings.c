#include <furi.h>
#include <math.h>
#include <stddef.h>
#include <gui/elements.h>
#include <assets_icons.h>

#include "../desktop_i.h"
#include "desktop_view_quick_settings.h"

typedef enum {
    DesktopQuickSettingsIndexBrightness,
    DesktopQuickSettingsIndexVolume,
    DesktopQuickSettingsIndexBluetooth,
    DesktopQuickSettingsIndexDummy,
    DesktopQuickSettingsIndexVibro,
    DesktopQuickSettingsIndexMute,
    DesktopQuickSettingsIndexHand,
    DesktopQuickSettingsIndexStealth,
    DesktopQuickSettingsIndexTotalCount
} DesktopQuickSettingsIndex;

// One page: two direct-adjust vertical sliders and a 2x3 toggle grid.
#define DESKTOP_QUICK_SETTINGS_SLIDER_TOP    18
#define DESKTOP_QUICK_SETTINGS_SLIDER_HEIGHT 43
#define DESKTOP_QUICK_SETTINGS_SLIDER_WIDTH  17

static uint8_t desktop_quick_settings_level_from_value(float value) {
    return CLAMP(
        (int32_t)roundf(value * (DESKTOP_QUICK_SETTINGS_LEVELS - 1)),
        DESKTOP_QUICK_SETTINGS_LEVELS - 1,
        0);
}

void desktop_quick_settings_set_callback(
    DesktopQuickSettingsView* quick_settings,
    DesktopQuickSettingsViewCallback callback,
    void* context) {
    furi_assert(quick_settings);
    furi_assert(callback);
    quick_settings->callback = callback;
    quick_settings->context = context;
}

void desktop_quick_settings_reset(
    DesktopQuickSettingsView* quick_settings,
    float brightness,
    float volume,
    bool vibro,
    bool dummy,
    bool bluetooth,
    bool left_hand,
    bool stealth,
    uint8_t restore_volume) {
    furi_assert(quick_settings);
    with_view_model(
        quick_settings->view,
        DesktopQuickSettingsViewModel * model,
        {
            model->idx = 0;
            model->last_button = DesktopQuickSettingsIndexBluetooth;
            model->restore_volume = restore_volume;
            model->bluetooth = bluetooth;
            model->left_hand = left_hand;
            model->brightness = desktop_quick_settings_level_from_value(brightness);
            model->volume = desktop_quick_settings_level_from_value(volume);
            model->vibro = vibro;
            model->dummy = dummy;
            model->stealth = stealth;
        },
        true);
}

// A coherent snapshot avoids repeated view locks for Mute and its saved level.
DesktopQuickSettingsViewModel desktop_quick_settings_snapshot(DesktopQuickSettingsView* quick_settings) {
    DesktopQuickSettingsViewModel result;
    with_view_model(
        quick_settings->view,
        DesktopQuickSettingsViewModel * model,
        { result = *model; },
        false);
    return result;
}

static void desktop_quick_settings_button(
    Canvas* canvas,
    int x,
    int y,
    int w,
    int8_t text_dx,
    const char* label,
    bool on,
    bool selected) {
    if(on) {
        canvas_draw_rbox(canvas, x, y, w, 14, 3);
        canvas_set_color(canvas, ColorWhite);
    } else {
        canvas_draw_rframe(canvas, x, y, w, 14, 3);
    }
    canvas_draw_str_aligned(
        canvas, x + w / 2 + text_dx, y + 7, AlignCenter, AlignCenter, label);
    canvas_set_color(canvas, ColorBlack);
    if(selected) elements_frame(canvas, x - 1, y - 1, w + 2, 15);
}

static void desktop_quick_settings_draw_callback(Canvas* canvas, void* model) {
    DesktopQuickSettingsViewModel* m = model;
    canvas_set_color(canvas, ColorBlack);
    // Leave the clipped door art in place around the controls.
    canvas_draw_icon(canvas, -58, STATUS_BAR_Y_SHIFT, &I_DoorLeft_70x55);
    canvas_draw_icon(canvas, 117, STATUS_BAR_Y_SHIFT, &I_DoorRight_70x55);
    canvas_set_font(canvas, FontSecondary);
    for(uint8_t i = 0; i < 2; ++i) {
        const int x = 14 + 20 * i;
        const int y = DESKTOP_QUICK_SETTINGS_SLIDER_TOP;
        const int w = DESKTOP_QUICK_SETTINGS_SLIDER_WIDTH;
        const int h = DESKTOP_QUICK_SETTINGS_SLIDER_HEIGHT;
        const uint8_t level = i == 0 ? m->brightness : m->volume;
        const int fill = ((h - 2) * level) / (DESKTOP_QUICK_SETTINGS_LEVELS - 1);
        const Icon* icon = i == 0 ? &I_Pin_star_7x7 : &I_Volup_8x6;
        if(m->idx == i) elements_bold_rounded_frame(canvas, x - 1, y - 1, w + 1, h + 2);
        canvas_draw_rframe(canvas, x, y, w, h, 4);
        canvas_draw_icon(canvas, x + (w - icon_get_width(icon)) / 2, y + 6, icon);
        char text[4];
        if(level == 20) {
            memcpy(text, "100", sizeof(text));
        } else {
            const unsigned pos = level >= 2;
            text[0] = '0' + (level >> 1);
            text[pos] = (level & 1) ? '5' : '0';
            text[pos + 1] = '\0';
        }
        canvas_draw_str_aligned(canvas, x + w / 2, y + 30, AlignCenter, AlignCenter, text);
        if(fill) {
            canvas_set_color(canvas, ColorXOR);
            canvas_draw_box(canvas, x + 1, y + h - 1 - fill, w - 2, fill);
        }
        canvas_set_color(canvas, ColorBlack);
    }
    static const struct {
        uint8_t x, y, width;
        int8_t text_dx;
        const char* text;
    } buttons[] = {
        {53, 17, 20, 0, "BT"},
        {76, 17, 36, -1, "Dummy"},
        {53, 33, 26, -1, "Vibro"},
        {82, 33, 28, 0, "Mute"},
        {53, 49, 25, 0, "Right"},
        {81, 49, 34, 0, "Stealth"}};
    const bool states[] = {m->bluetooth, m->dummy, m->vibro, m->volume == 0, m->left_hand, m->stealth};
    for(size_t i = 0; i < COUNT_OF(buttons); ++i) {
        const unsigned index = DesktopQuickSettingsIndexBluetooth + i;
        const char* label = (index == DesktopQuickSettingsIndexHand && m->left_hand) ?
                                "Left" :
                                buttons[i].text;
        desktop_quick_settings_button(
            canvas,
            buttons[i].x,
            buttons[i].y,
            buttons[i].width,
            buttons[i].text_dx,
            label,
            states[i],
            m->idx == index);
    }
}

View* desktop_quick_settings_get_view(DesktopQuickSettingsView* quick_settings) {
    furi_assert(quick_settings);
    return quick_settings->view;
}

static const uint8_t desktop_quick_settings_focus[][DesktopQuickSettingsIndexTotalCount] = {
    [InputKeyLeft] = {0, 0, 1, 2, 1, 4, 1, 6},
    [InputKeyRight] = {1, 1, 3, 3, 5, 5, 7, 7},
    [InputKeyUp] = {0, 1, 2, 3, 2, 3, 4, 5},
    [InputKeyDown] = {0, 1, 4, 5, 6, 7, 6, 7},
};

static const uint8_t quick_toggle_offsets[] = {
    offsetof(DesktopQuickSettingsViewModel, bluetooth),
    offsetof(DesktopQuickSettingsViewModel, dummy),
    offsetof(DesktopQuickSettingsViewModel, vibro),
    0,
    offsetof(DesktopQuickSettingsViewModel, left_hand),
    offsetof(DesktopQuickSettingsViewModel, stealth),
};
static const uint8_t quick_toggle_events[] = {
    DesktopQuickSettingsEventBluetoothChanged,
    DesktopQuickSettingsEventDummyChanged,
    DesktopQuickSettingsEventVibroChanged,
    DesktopQuickSettingsEventMuteChanged,
    DesktopQuickSettingsEventHandChanged,
    DesktopQuickSettingsEventStealthChanged,
};

static bool desktop_quick_settings_input_callback(InputEvent* event, void* context) {
    furi_assert(event);
    furi_assert(context);
    DesktopQuickSettingsView* quick_settings = context;
    if(event->key == InputKeyBack) return false;
    if(event->type != InputTypeShort && event->type != InputTypeRepeat) return true;
    bool notify = false;
    DesktopEvent desktop_event = DesktopQuickSettingsEventSave;
    bool redraw = false;
    with_view_model(
        quick_settings->view,
        DesktopQuickSettingsViewModel * model,
        {
            const uint8_t old_idx = model->idx;
            const bool vertical = event->key == InputKeyUp || event->key == InputKeyDown;
            if(vertical && old_idx < DesktopQuickSettingsIndexBluetooth) {
                uint8_t* level = old_idx == DesktopQuickSettingsIndexBrightness ?
                                     &model->brightness :
                                     &model->volume;
                const uint8_t next = CLAMP(
                    (int)*level + (event->key == InputKeyUp ? 1 : -1),
                    DESKTOP_QUICK_SETTINGS_LEVELS - 1,
                    0);
                if(*level != next) {
                    *level = next;
                    if(old_idx == DesktopQuickSettingsIndexVolume && next)
                        model->restore_volume = next;
                    desktop_event = old_idx == DesktopQuickSettingsIndexBrightness ?
                                        DesktopQuickSettingsEventBrightnessChanged :
                                        DesktopQuickSettingsEventVolumeChanged;
                    notify = true;
                }
            } else if(vertical || event->key == InputKeyLeft || event->key == InputKeyRight) {
                uint8_t next = desktop_quick_settings_focus[event->key][old_idx];
                if(event->key == InputKeyRight && old_idx == DesktopQuickSettingsIndexVolume) {
                    next = model->last_button;
                }
                model->idx = next;
                if(next >= DesktopQuickSettingsIndexBluetooth) {
                    model->last_button = next;
                }
                // Preserve save-on-horizontal-exit as well as deferred save on scene exit.
                notify = !vertical && next != old_idx;
            } else if(event->key == InputKeyOk && event->type == InputTypeShort) {
                if(old_idx >= DesktopQuickSettingsIndexBluetooth) {
                    const unsigned button = old_idx - DesktopQuickSettingsIndexBluetooth;
                    if(old_idx == DesktopQuickSettingsIndexMute) {
                        if(model->volume) {
                            model->restore_volume = model->volume;
                            model->volume = 0;
                        } else {
                            model->volume = model->restore_volume;
                        }
                    } else {
                        bool* state = (bool*)((unsigned char*)model + quick_toggle_offsets[button]);
                        *state = !*state;
                    }
                    desktop_event = quick_toggle_events[button];
                    notify = true;
                }
            }
            redraw = notify || model->idx != old_idx;
        },
        redraw);
    if(notify) quick_settings->callback(desktop_event, quick_settings->context);
    return true;
}

DesktopQuickSettingsView* desktop_quick_settings_alloc(void) {
    DesktopQuickSettingsView* quick_settings = malloc(sizeof(DesktopQuickSettingsView));
    quick_settings->view = view_alloc();
    view_allocate_model(
        quick_settings->view, ViewModelTypeLocking, sizeof(DesktopQuickSettingsViewModel));
    view_set_context(quick_settings->view, quick_settings);
    view_set_draw_callback(quick_settings->view, desktop_quick_settings_draw_callback);
    view_set_input_callback(quick_settings->view, desktop_quick_settings_input_callback);

    return quick_settings;
}

void desktop_quick_settings_free(DesktopQuickSettingsView* quick_settings) {
    furi_assert(quick_settings);

    view_free(quick_settings->view);
    free(quick_settings);
}
