#include "receiver_info.h"

#include <assets_icons.h>
#include <input/input.h>
#include <gui/elements.h>
#include <stdio.h>
#include <string.h>

struct SubGhzViewReceiverInfo {
    View* view;
    SubGhzViewReceiverInfoCallback callback;
    void* context;
};

typedef struct {
    FuriString* frequency_str;
    FuriString* modulation_str;
    FuriString* text;
    bool parse_ok;
    bool show_save;
    bool show_send;
    uint16_t history_idx;
    uint16_t history_total;
} SubGhzViewReceiverInfoModel;

void subghz_view_receiver_info_set_callback(
    SubGhzViewReceiverInfo* instance,
    SubGhzViewReceiverInfoCallback callback,
    void* context) {
    furi_assert(instance);
    instance->callback = callback;
    instance->context = context;
}

void subghz_view_receiver_info_set_data(
    SubGhzViewReceiverInfo* instance,
    const char* frequency_str,
    const char* modulation_str,
    const char* text,
    bool show_save,
    bool show_send,
    uint16_t history_idx,
    uint16_t history_total) {
    furi_assert(instance);
    with_view_model(
        instance->view,
        SubGhzViewReceiverInfoModel * model,
        {
            furi_string_set(model->frequency_str, frequency_str);
            furi_string_set(model->modulation_str, modulation_str);
            furi_string_set(model->text, text);
            model->parse_ok = true;
            model->show_save = show_save;
            model->show_send = show_send;
            model->history_idx = history_idx;
            model->history_total = history_total;
        },
        true);
}

void subghz_view_receiver_info_set_error(
    SubGhzViewReceiverInfo* instance,
    uint16_t history_idx,
    uint16_t history_total) {
    furi_assert(instance);
    with_view_model(
        instance->view,
        SubGhzViewReceiverInfoModel * model,
        {
            furi_string_reset(model->frequency_str);
            furi_string_reset(model->modulation_str);
            furi_string_reset(model->text);
            model->parse_ok = false;
            model->show_save = false;
            model->show_send = false;
            model->history_idx = history_idx;
            model->history_total = history_total;
        },
        true);
}

void subghz_view_receiver_info_set_index(
    SubGhzViewReceiverInfo* instance,
    uint16_t history_idx,
    uint16_t history_total) {
    furi_assert(instance);
    bool updated = false;
    with_view_model(
        instance->view,
        SubGhzViewReceiverInfoModel * model,
        {
            if((model->history_idx != history_idx) || (model->history_total != history_total)) {
                model->history_idx = history_idx;
                model->history_total = history_total;
                updated = true;
            }
        },
        updated);
}

void subghz_view_receiver_info_reset(SubGhzViewReceiverInfo* instance) {
    furi_assert(instance);
    with_view_model(
        instance->view,
        SubGhzViewReceiverInfoModel * model,
        {
            furi_string_reset(model->frequency_str);
            furi_string_reset(model->modulation_str);
            furi_string_reset(model->text);
            model->parse_ok = false;
            model->show_save = false;
            model->show_send = false;
            model->history_idx = 0;
            model->history_total = 0;
        },
        false);
}

static void subghz_view_receiver_info_fit_width(Canvas* canvas, FuriString* str, size_t max_w) {
    if(canvas_string_width(canvas, furi_string_get_cstr(str)) <= max_w) {
        return;
    }
    const size_t dots_w = canvas_string_width(canvas, "..");
    const size_t limit = (max_w > dots_w) ? (max_w - dots_w) : 0;
    while((furi_string_size(str) > 0) &&
          (canvas_string_width(canvas, furi_string_get_cstr(str)) > limit)) {
        furi_string_left(str, furi_string_size(str) - 1);
    }
    furi_string_cat(str, "..");
}

static void subghz_view_receiver_info_draw_text(
    Canvas* canvas,
    const char* text,
    bool has_frequency,
    bool has_bottom_bar) {
    const size_t font_height = canvas_current_font_height(canvas);
    const int32_t max_y = has_bottom_bar ? 52 : (int32_t)canvas_height(canvas);
    const size_t canvas_w = canvas_width(canvas);
    FuriString* line = furi_string_alloc();
    int32_t y = 0;

    const char* start = text;
    while((*start != '\0') && ((y + 8) <= max_y)) {
        const char* nl = strchr(start, '\n');
        size_t len = nl ? (size_t)(nl - start) : strlen(start);
        size_t trim_len = len;
        while((trim_len > 0) && (start[trim_len - 1] == '\r')) {
            trim_len--;
        }

        const bool is_first_line = (y == 0);
        const bool is_last_line = ((y + (int32_t)font_height + 8) > max_y);
        const size_t max_w = (is_first_line && has_frequency) ? 77 : canvas_w;

        if(trim_len == 0) {
            y += font_height;
            if(!nl) break;
            start = nl + 1;
            continue;
        }

        furi_string_set_strn(line, start, trim_len);
        if((canvas_string_width(canvas, furi_string_get_cstr(line)) <= max_w) || is_first_line ||
           is_last_line) {
            subghz_view_receiver_info_fit_width(canvas, line, max_w);
            canvas_draw_str_aligned(canvas, 0, y, AlignLeft, AlignTop, furi_string_get_cstr(line));
            y += font_height;
            if(!nl) break;
            start = nl + 1;
        } else {
            size_t fit_len = trim_len;
            while(fit_len > 1) {
                furi_string_set_strn(line, start, fit_len);
                if(canvas_string_width(canvas, furi_string_get_cstr(line)) <= max_w) {
                    break;
                }
                fit_len--;
            }
            canvas_draw_str_aligned(canvas, 0, y, AlignLeft, AlignTop, furi_string_get_cstr(line));
            y += font_height;
            start += fit_len;
        }
    }

    furi_string_free(line);
}

static void
    subghz_view_receiver_info_draw_send_button(Canvas* canvas, int32_t x, const char* str) {
    const size_t button_height = 12;
    const size_t vertical_offset = 3;
    const size_t horizontal_offset = 1;
    const size_t string_width = canvas_string_width(canvas, str);
    const Icon* icon = &I_ButtonCenter_7x7;
    const int32_t icon_h_offset = 3;
    const int32_t icon_width_with_offset = icon_get_width(icon) + icon_h_offset;
    const int32_t icon_v_offset = icon_get_height(icon) + vertical_offset;
    const size_t button_width = string_width + horizontal_offset * 2 + icon_width_with_offset;
    const int32_t y = canvas_height(canvas);

    canvas_draw_box(canvas, x, y - button_height, button_width, button_height);

    canvas_draw_line(canvas, x - 1, y, x - 1, y - button_height + 0);
    canvas_draw_line(canvas, x - 2, y, x - 2, y - button_height + 1);
    canvas_draw_line(canvas, x - 3, y, x - 3, y - button_height + 2);

    canvas_draw_line(canvas, x + button_width + 0, y, x + button_width + 0, y - button_height + 0);
    canvas_draw_line(canvas, x + button_width + 1, y, x + button_width + 1, y - button_height + 1);
    canvas_draw_line(canvas, x + button_width + 2, y, x + button_width + 2, y - button_height + 2);

    canvas_invert_color(canvas);
    canvas_draw_icon(canvas, x + horizontal_offset, y - icon_v_offset, icon);
    canvas_draw_str(
        canvas, x + horizontal_offset + icon_width_with_offset, y - vertical_offset, str);
    canvas_invert_color(canvas);
}

static void subghz_view_receiver_info_draw(Canvas* canvas, SubGhzViewReceiverInfoModel* model) {
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);
    canvas_set_font(canvas, FontSecondary);

    char idx_str[16] = {0};
    int32_t nav_right = 0;
    if(model->history_total > 1) {
        snprintf(
            idx_str,
            sizeof(idx_str),
            "%u/%u",
            (unsigned int)(model->history_idx + 1),
            (unsigned int)model->history_total);
        nav_right = 8 + (int32_t)canvas_string_width(canvas, idx_str);
    }

    if(model->parse_ok) {
        bool has_frequency = furi_string_size(model->frequency_str) > 0;
        bool has_bottom_bar = model->show_save || model->show_send || (model->history_total > 1);

        if(has_frequency) {
            canvas_draw_str_aligned(
                canvas, 78, 0, AlignLeft, AlignTop, furi_string_get_cstr(model->frequency_str));
        }
        if(furi_string_size(model->modulation_str)) {
            canvas_draw_str_aligned(
                canvas, 113, 0, AlignLeft, AlignTop, furi_string_get_cstr(model->modulation_str));
        }
        if(furi_string_size(model->text)) {
            subghz_view_receiver_info_draw_text(
                canvas, furi_string_get_cstr(model->text), has_frequency, has_bottom_bar);
        }

        if(model->show_save) {
            elements_button_right(canvas, "Save");
        }
        if(model->show_send) {
            const char* send_label = "Send";
            const int32_t send_w = (int32_t)canvas_string_width(canvas, send_label) + 2 +
                                   icon_get_width(&I_ButtonCenter_7x7) + 3;
            int32_t send_x = ((int32_t)canvas_width(canvas) - send_w) / 2;
            if((nav_right > 0) && ((send_x - 3) < (nav_right + 2))) {
                send_x = nav_right + 5;
                int32_t right_limit = (int32_t)canvas_width(canvas);
                if(model->show_save) {
                    const int32_t save_w = (int32_t)canvas_string_width(canvas, "Save") + 6 +
                                           icon_get_width(&I_ButtonRight_4x7) + 3;
                    right_limit = (int32_t)canvas_width(canvas) - save_w - 3 - 2;
                }
                const int32_t max_send_x = right_limit - send_w - 3;
                if(send_x > max_send_x) send_x = max_send_x;
            }
            subghz_view_receiver_info_draw_send_button(canvas, send_x, send_label);
        }
    } else {
        canvas_draw_icon(canvas, 83, 22, &I_WarningDolphinFlip_45x42);
        canvas_draw_str_aligned(canvas, 13, 8, AlignLeft, AlignBottom, "Error history parse.");
    }

    if(model->history_total > 1) {
        canvas_set_color(canvas, ColorBlack);
        canvas_set_font(canvas, FontSecondary);
        if(model->history_idx > 0) {
            canvas_draw_icon(canvas, 0, 53, &I_ButtonUp_7x4);
        }
        if(model->history_idx + 1 < model->history_total) {
            canvas_draw_icon(canvas, 0, 59, &I_ButtonDown_7x4);
        }
        canvas_draw_str(canvas, 8, 61, idx_str);
    }
}

static bool subghz_view_receiver_info_input(InputEvent* event, void* context) {
    furi_assert(context);
    SubGhzViewReceiverInfo* instance = context;
    bool consumed = false;

    if(instance->callback == NULL) {
        return false;
    }

    if(event->key == InputKeyOk) {
        bool show_send = false;
        with_view_model(
            instance->view,
            SubGhzViewReceiverInfoModel * model,
            { show_send = model->parse_ok && model->show_send; },
            false);
        if(show_send) {
            if(event->type == InputTypePress) {
                instance->callback(SubGhzCustomEventSceneReceiverInfoTxStart, instance->context);
            } else if(event->type == InputTypeRelease) {
                instance->callback(SubGhzCustomEventSceneReceiverInfoTxStop, instance->context);
            }
            consumed = true;
        }
    } else if(event->key == InputKeyRight) {
        bool show_save = false;
        with_view_model(
            instance->view,
            SubGhzViewReceiverInfoModel * model,
            { show_save = model->parse_ok && model->show_save; },
            false);
        if(show_save) {
            if(event->type == InputTypeShort) {
                instance->callback(SubGhzCustomEventSceneReceiverInfoSave, instance->context);
            }
            consumed = true;
        }
    } else if(
        event->key == InputKeyUp &&
        (event->type == InputTypeShort || event->type == InputTypeRepeat)) {
        instance->callback(SubGhzCustomEventSceneReceiverInfoPrev, instance->context);
        consumed = true;
    } else if(
        event->key == InputKeyDown &&
        (event->type == InputTypeShort || event->type == InputTypeRepeat)) {
        instance->callback(SubGhzCustomEventSceneReceiverInfoNext, instance->context);
        consumed = true;
    }

    return consumed;
}

SubGhzViewReceiverInfo* subghz_view_receiver_info_alloc(void) {
    SubGhzViewReceiverInfo* instance = malloc(sizeof(SubGhzViewReceiverInfo));

    instance->view = view_alloc();
    instance->callback = NULL;
    instance->context = NULL;

    view_allocate_model(instance->view, ViewModelTypeLocking, sizeof(SubGhzViewReceiverInfoModel));
    view_set_context(instance->view, instance);
    view_set_draw_callback(instance->view, (ViewDrawCallback)subghz_view_receiver_info_draw);
    view_set_input_callback(instance->view, subghz_view_receiver_info_input);

    with_view_model(
        instance->view,
        SubGhzViewReceiverInfoModel * model,
        {
            model->frequency_str = furi_string_alloc();
            model->modulation_str = furi_string_alloc();
            model->text = furi_string_alloc();
            model->parse_ok = false;
            model->show_save = false;
            model->show_send = false;
            model->history_idx = 0;
            model->history_total = 0;
        },
        false);

    return instance;
}

void subghz_view_receiver_info_free(SubGhzViewReceiverInfo* instance) {
    furi_assert(instance);

    with_view_model(
        instance->view,
        SubGhzViewReceiverInfoModel * model,
        {
            furi_string_free(model->frequency_str);
            furi_string_free(model->modulation_str);
            furi_string_free(model->text);
        },
        false);

    view_free(instance->view);
    free(instance);
}

View* subghz_view_receiver_info_get_view(SubGhzViewReceiverInfo* instance) {
    furi_assert(instance);
    return instance->view;
}
