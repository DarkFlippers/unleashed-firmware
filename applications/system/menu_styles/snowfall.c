/**
 * @file snowfall.c
 * Snowfall main menu style, drawn at the native 128x64 resolution.
 */
#include "menu_style_helpers.h"

#define SNOWFALL_FRAME_MS 333U // Use the Menu view's existing refresh, not a second timer.

// 19 x 25, XBM row order.
static const uint8_t snowfall_tree[] = {
    0x00, 0x02, 0x00, 0x00, 0x07, 0x00, 0x80, 0x0f, 0x00, 0x00, 0x07, 0x00, 0x00, 0x02, 0x00,
    0x00, 0x03, 0x00, 0x80, 0x07, 0x00, 0xc0, 0x0f, 0x00, 0xe0, 0x1e, 0x00, 0xf0, 0x3e, 0x00,
    0x60, 0x1c, 0x00, 0x40, 0x0c, 0x00, 0xe0, 0x1e, 0x00, 0xf0, 0x3f, 0x00, 0xb8, 0x6f, 0x00,
    0x1c, 0xc7, 0x00, 0xbe, 0xef, 0x01, 0xf8, 0xff, 0x00, 0xf0, 0x7f, 0x00, 0xd8, 0xf7, 0x00,
    0x8c, 0xe3, 0x01, 0xde, 0xf7, 0x03, 0xff, 0xff, 0x07, 0x00, 0x07, 0x00, 0x00, 0x07, 0x00,
};

// 20 x 11, XBM row order.
static const uint8_t snowfall_gifts[] = {
    0x00, 0x36, 0x00, 0x00, 0x5a, 0x00, 0x36, 0x1c, 0x00, 0x5a, 0xfe,
    0x03, 0x1c, 0x22, 0x02, 0xff, 0x22, 0x02, 0x89, 0xfe, 0x03, 0x89,
    0x22, 0x02, 0xff, 0x22, 0x02, 0x89, 0xfe, 0x03, 0xff, 0x00, 0x00,
};

static void snowfall_star(Canvas* canvas, int32_t x, int32_t y, bool large) {
    const int32_t arm = large ? 3 : 1;
    canvas_draw_line(canvas, x - arm, y, x + arm, y);
    canvas_draw_line(canvas, x, y - arm, x, y + arm);
    if(large) {
        canvas_draw_dot(canvas, x - 2, y - 2);
        canvas_draw_dot(canvas, x + 2, y - 2);
        canvas_draw_dot(canvas, x - 2, y + 2);
        canvas_draw_dot(canvas, x + 2, y + 2);
    }
}

static void snowfall_garland(Canvas* canvas, uint32_t phase) {
    for(int32_t x = 0; x < 128; x += 16) {
        const int32_t left = (x & 16) ? 5 : 1;
        const int32_t right = 6 - left;
        canvas_draw_line(canvas, x, left, x + 7, 7);
        canvas_draw_line(canvas, x + 7, 7, x + 15, right);
        const int32_t y = 10 + (left == 1);
        canvas_draw_line(canvas, x + 7, 8, x + 7, y);
        canvas_draw_frame(canvas, x + 6, y, 3, 3);
        if((((uint32_t)(x / 16) + phase / 2) & 3) == 0) {
            canvas_draw_dot(canvas, x + 7, y + 1);
            canvas_draw_dot(canvas, x + 4, y + 1);
            canvas_draw_dot(canvas, x + 10, y + 1);
        }
    }
}

static void snowfall_flakes(Canvas* canvas, uint32_t phase) {
    // Two gutters: snow never overlaps a menu label or the lower decorations.
    for(uint32_t i = 0; i < 12; ++i) {
        const uint32_t fall = 2 + i % 2;
        const int32_t x = 3 + (i % 6) * 3 + (phase / 2 + i) % 2 + (i >= 6 ? 104 : 0);
        const int32_t y = 17 + (i * 13 + phase * fall) % (i < 6 ? 15 : 30);
        if(i % 4 == 0) {
            snowfall_star(canvas, x, y, false);
        } else {
            canvas_draw_dot(canvas, x, y);
        }
    }
}

static void snowfall_bank(Canvas* canvas) {
    canvas_draw_line(canvas, 0, 60, 10, 58);
    canvas_draw_line(canvas, 10, 58, 24, 58);
    canvas_draw_line(canvas, 24, 58, 41, 62);
    canvas_draw_line(canvas, 83, 62, 103, 58);
    canvas_draw_line(canvas, 103, 58, 118, 59);
    canvas_draw_line(canvas, 118, 59, 127, 61);
    canvas_draw_xbm(canvas, 1, 34, 19, 25, snowfall_tree);
    canvas_draw_xbm(canvas, 107, 48, 20, 11, snowfall_gifts);
}

static void snowfall_draw(Canvas* canvas, MenuModel* model) {
    // The animation keeps its phase when a key press resets the label scroll counter.
    const uint32_t phase = furi_get_tick() / furi_ms_to_ticks(SNOWFALL_FRAME_MS);
    canvas_set_color(canvas, ColorBlack);
    snowfall_garland(canvas, phase);
    snowfall_flakes(canvas, phase);
    snowfall_bank(canvas);
    canvas_draw_rframe(canvas, 22, 27, 84, 18, 3);
    snowfall_star(canvas, 30, 35, true);

    const size_t current = model->position;
    const size_t rows[] = {
        current ? current - 1 : model->count - 1,
        current,
        current == model->count - 1 ? 0 : current + 1,
    };
    for(size_t row = 0; row < COUNT_OF(rows); ++row) {
        if((row != 1 && model->count == 1) || (row == 0 && model->count == 2)) continue;
        const bool selected = row == 1;
        const char* label = model->items[rows[row]].label;
        const int32_t y = 24 + row * 14;
        canvas_set_font(canvas, selected ? FontPrimary : FontSecondary);
        if(canvas_string_width(canvas, label) <= 64) {
            canvas_draw_str(canvas, 37, y, label);
        } else {
            elements_scrollable_text_line_str(
                canvas, 37, y, 64, label, menu_style_scroll(model, selected), !selected, false);
        }
    }
}

static size_t snowfall_navigate(MenuModel* model, InputKey key) {
    return menu_style_navigate_list(model, key);
}

static const MenuStyle snowfall_style = {
    .draw = snowfall_draw,
    .navigate = snowfall_navigate,
};

MENU_STYLE_PLUGIN(snowfall_style, menu_style_snowfall_ep)
