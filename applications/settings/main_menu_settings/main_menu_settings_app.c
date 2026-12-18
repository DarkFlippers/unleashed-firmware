#include <furi.h>
#include <gui/gui.h>
#include <gui/view.h>
#include <gui/view_dispatcher.h>
#include <gui/elements.h>
#include <dialogs/dialogs.h>
#include <storage/storage.h>
#include <toolbox/path.h>
#include <flipper_application/flipper_application.h>
#include <notification/notification_messages.h>
#include <desktop/desktop.h>
#include <desktop/desktop_settings.h>
#include <loader/loader.h>
#include <applications.h>
#include <assets_icons.h>
#include "main_menu_settings_icons.h"

#define TAG "MainMenuSettings"

#define MAIN_MENU_SETTINGS_NAME      "Settings"
#define MAIN_MENU_SETTINGS_PATH      INT_PATH(LOADER_MENU_SETTINGS_FILE_NAME)
#define MAIN_MENU_SETTINGS_TEMP_PATH INT_PATH(LOADER_MENU_SETTINGS_FILE_NAME ".tmp")
#define MAIN_MENU_CONFIG_MAX_SIZE    (4096U)

#define FRAME_HEIGHT     12
#define VISIBLE_ITEMS    4U
#define MOVE_OFFSET      5U
#define FIRST_APP_IDX    3U
#define MENU_STYLES_MAX  (UINT8_MAX - 1)
#define SCROLL_INTERVAL  333
#define SCROLL_DELAY     2
#define HOLD_DELAY_MS    180U
#define HOLD_DURATION_MS 680U
#define HOLD_TICK_MS     30U

static const char* const main_menu_ext_icon_names[LoaderMenuExtIconCount] = {
    [LoaderMenuExtIconZoom] = "Zoom",
    [LoaderMenuExtIconSmooth] = "Smooth",
    [LoaderMenuExtIconFrame] = "Frame",
    [LoaderMenuExtIconNative] = "10px",
};

typedef enum {
    MainMenuSettingsViewList,
} MainMenuSettingsView;

typedef enum {
    MainMenuSettingsEventSave,
    MainMenuSettingsEventSaveFeedback,
    MainMenuSettingsEventSaveStyle,
    MainMenuSettingsEventLocked,
    MainMenuSettingsEventAddExternal,
} MainMenuSettingsEvent;

typedef enum {
    MainMenuEntryMenuStyle,
    MainMenuEntryIconMode,
    MainMenuEntryAddExternal,
    MainMenuEntryBuiltin,
    MainMenuEntryExternal,
} MainMenuEntryKind;

typedef struct {
    FuriString* file;
    FuriString* name;
} MainMenuStyleEntry;

typedef struct {
    MainMenuEntryKind kind;
    const char* name;
    char* owned_name;
    char* path;
    const Icon* icon;
    uint8_t* custom_icon;
    bool hidden;
    bool locked;
} MainMenuEntry;

typedef struct {
    MainMenuEntry* items;
    size_t count;
    size_t capacity;
    size_t item_idx;
    size_t list_offset;
    size_t move_origin_idx;
    size_t scroll_counter;
    bool moving;
    bool holding_ok;
    uint32_t hold_start_tick;
    uint8_t hold_progress;
    LoaderMenuExtIconMode ext_icon_mode;
    MainMenuStyleEntry* styles;
    size_t styles_count;
    size_t style_idx;
    bool styles_loaded;
    char menu_style[32];
} MainMenuSettingsModel;

typedef struct {
    Gui* gui;
    DialogsApp* dialogs;
    NotificationApp* notifications;
    ViewDispatcher* view_dispatcher;
    View* view;
    FuriTimer* scroll_timer;
    FuriTimer* hold_timer;
} MainMenuSettingsApp;

static void main_menu_entry_clear(MainMenuEntry* entry) {
    free(entry->owned_name);
    free(entry->path);
    free(entry->custom_icon);
    memset(entry, 0, sizeof(MainMenuEntry));
}

static bool main_menu_model_reserve(MainMenuSettingsModel* model, size_t needed) {
    if(needed <= model->capacity) return true;
    size_t new_cap = model->capacity ? model->capacity * 2 : 16;
    while(new_cap < needed) {
        new_cap *= 2;
    }
    MainMenuEntry* next = realloc(model->items, new_cap * sizeof(MainMenuEntry));
    if(!next) return false;
    model->items = next;
    model->capacity = new_cap;
    return true;
}

static const Icon* main_menu_settings_icon_for_name(const char* name) {
    if(strcmp(name, LOADER_APPLICATIONS_NAME) == 0) return &I_Apps_10px;
    if(strcmp(name, "Sub-GHz") == 0) return &I_sub1_10px;
    if(strcmp(name, "Sub-GHz Remote") == 0) return &I_subrem_10px;
    if(strcmp(name, "125 kHz RFID") == 0) return &I_125_10px;
    if(strcmp(name, "NFC") == 0) return &I_Nfc_10px;
    if(strcmp(name, "Infrared") == 0) return &I_ir_10px;
    if(strcmp(name, "GPIO") == 0) return &I_gpio_10px;
    if(strcmp(name, "iButton") == 0) return &I_ibutt_10px;
    if(strcmp(name, "Bad USB") == 0) return &I_badusb_10px;
    if(strcmp(name, "U2F") == 0) return &I_u2f_10px;
    if(strcmp(name, "Clock") == 0) return &I_clock_10px;
    if(strcmp(name, MAIN_MENU_SETTINGS_NAME) == 0) return &I_settings_10px;
    return &I_Apps_10px;
}

static size_t main_menu_settings_total_slots(void) {
    return 1 + FLIPPER_APPS_COUNT + FLIPPER_EXTERNAL_APPS_COUNT + 1;
}

static const char* main_menu_settings_slot_name(size_t slot) {
    if(slot == 0) return LOADER_APPLICATIONS_NAME;
    slot--;
    if(slot < FLIPPER_APPS_COUNT) return FLIPPER_APPS[slot].name;
    slot -= FLIPPER_APPS_COUNT;
    if(slot < FLIPPER_EXTERNAL_APPS_COUNT) return FLIPPER_EXTERNAL_APPS[slot].name;
    return MAIN_MENU_SETTINGS_NAME;
}

static bool main_menu_settings_has_ext_path(const MainMenuSettingsModel* model, const char* path) {
    for(size_t i = 0; i < model->count; i++) {
        if(model->items[i].kind == MainMenuEntryExternal &&
           strcmp(model->items[i].path, path) == 0) {
            return true;
        }
    }
    return false;
}

static bool main_menu_settings_make_ext_entry(
    Storage* storage,
    const char* path,
    MainMenuEntry* out_entry) {
    memset(out_entry, 0, sizeof(MainMenuEntry));

    FuriString* fap_path = furi_string_alloc_set_str(path);
    FuriString* app_name = furi_string_alloc();
    uint8_t* raw_icon = malloc(FAP_MANIFEST_MAX_ICON_SIZE);
    raw_icon[0] = 0xFF; // Sentinel: valid CompressHeader.is_compressed is 0 or 1
    uint8_t* icon_ptr = raw_icon;

    bool loaded = flipper_application_load_name_and_icon(fap_path, storage, &icon_ptr, app_name);
    furi_string_free(fap_path);

    if(!loaded) {
        free(raw_icon);
        furi_string_free(app_name);
        return false;
    }

    if(furi_string_empty(app_name)) {
        path_extract_filename_no_ext(path, app_name);
    }

    out_entry->kind = MainMenuEntryExternal;
    out_entry->owned_name = strdup(furi_string_get_cstr(app_name));
    out_entry->name = out_entry->owned_name;
    out_entry->path = strdup(path);
    const uint16_t comp_size = (uint16_t)raw_icon[2] | ((uint16_t)raw_icon[3] << 8);
    const bool valid_icon = (raw_icon[0] == 0U) || (raw_icon[0] == 1U && comp_size > 0U &&
                                                    comp_size <= FAP_MANIFEST_MAX_ICON_SIZE - 4U);
    if(valid_icon) {
        out_entry->custom_icon = raw_icon;
    } else {
        free(raw_icon);
        out_entry->icon = &I_unknown_10px;
    }

    furi_string_free(app_name);
    return true;
}

static void main_menu_settings_styles_free(MainMenuSettingsModel* model) {
    for(size_t i = 0; i < model->styles_count; i++) {
        furi_string_free(model->styles[i].file);
        furi_string_free(model->styles[i].name);
    }
    free(model->styles);
    model->styles = NULL;
    model->styles_count = 0;
    model->styles_loaded = false;
}

static void main_menu_settings_styles_load(MainMenuSettingsModel* model) {
    main_menu_settings_styles_free(model);

    Desktop* desktop = furi_record_open(RECORD_DESKTOP);
    DesktopSettings* desktop_settings = malloc(sizeof(DesktopSettings));
    desktop_api_get_settings(desktop, desktop_settings);
    furi_record_close(RECORD_DESKTOP);
    strlcpy(model->menu_style, desktop_settings->menu_style, sizeof(model->menu_style));
    free(desktop_settings);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* dir = storage_file_alloc(storage);
    FuriString* path = furi_string_alloc();
    FuriString* name = furi_string_alloc();
    FuriString* file_name = furi_string_alloc();
    char file[64];
    uint8_t icon[FAP_MANIFEST_MAX_ICON_SIZE];
    uint8_t* icon_ptr = icon;

    if(storage_dir_open(dir, LOADER_MENU_STYLES_PATH)) {
        while(storage_dir_read(dir, NULL, file, sizeof(file))) {
            furi_string_set_str(file_name, file);
            if(!furi_string_start_with_str(file_name, LOADER_MENU_STYLE_PREFIX) ||
               !furi_string_end_with_str(file_name, ".fal")) {
                continue;
            }
            if(furi_string_size(file_name) >= sizeof(model->menu_style)) {
                continue;
            }
            if(model->styles_count >= MENU_STYLES_MAX) {
                break;
            }
            furi_string_printf(path, "%s/%s", LOADER_MENU_STYLES_PATH, file);
            if(!flipper_application_load_name_and_icon(path, storage, &icon_ptr, name)) {
                continue;
            }
            size_t pos = model->styles_count;
            model->styles = realloc(model->styles, (pos + 1) * sizeof(MainMenuStyleEntry));
            while(pos && furi_string_cmp(model->styles[pos - 1].name, name) > 0) {
                model->styles[pos] = model->styles[pos - 1];
                pos--;
            }
            model->styles[pos].file = furi_string_alloc_set_str(file);
            model->styles[pos].name = furi_string_alloc_set(name);
            model->styles_count++;
        }
        FS_Error error = storage_file_get_error(dir);
        if(error == FSE_OK || error == FSE_NOT_EXIST) {
            model->styles_loaded = true;
        }
    }

    storage_dir_close(dir);
    storage_file_free(dir);
    furi_string_free(path);
    furi_string_free(name);
    furi_string_free(file_name);
    furi_record_close(RECORD_STORAGE);

    model->style_idx = 0;
    for(size_t i = 0; i < model->styles_count; i++) {
        if(furi_string_equal_str(model->styles[i].file, model->menu_style)) {
            model->style_idx = i + 1;
            break;
        }
    }
}

static void main_menu_settings_save_style(MainMenuSettingsApp* app) {
    char style_file[32];
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        { strlcpy(style_file, model->menu_style, sizeof(style_file)); },
        false);

    Desktop* desktop = furi_record_open(RECORD_DESKTOP);
    DesktopSettings* settings = malloc(sizeof(DesktopSettings));
    desktop_api_get_settings(desktop, settings);
    strlcpy(settings->menu_style, style_file, sizeof(settings->menu_style));
    desktop_api_set_settings(desktop, settings);
    free(settings);
    furi_record_close(RECORD_DESKTOP);
}

static void main_menu_settings_load(MainMenuSettingsModel* model) {
    const size_t total = main_menu_settings_total_slots();
    const size_t settings_slot = total - 1;

    main_menu_model_reserve(model, total + 6);
    model->count = 0;
    model->ext_icon_mode = LoaderMenuExtIconZoom;

    // Row 0: menu style selector
    model->items[model->count++] = (MainMenuEntry){
        .kind = MainMenuEntryMenuStyle,
        .name = "Style",
    };

    // Row 1: external app icon scaling/frame mode selector
    model->items[model->count++] = (MainMenuEntry){
        .kind = MainMenuEntryIconMode,
        .name = "Ext Icon",
    };

    // Row 2: fixed action button to add an external .fap app
    model->items[model->count++] = (MainMenuEntry){
        .kind = MainMenuEntryAddExternal,
        .name = "Add external app",
    };

    bool* seen = calloc(total, sizeof(bool));
    size_t ext_count = 0;
    char* buf = NULL;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    if(storage_file_open(file, MAIN_MENU_SETTINGS_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        uint64_t fsize = storage_file_size(file);
        if(fsize > 0 && fsize <= MAIN_MENU_CONFIG_MAX_SIZE) {
            buf = malloc((size_t)fsize + 1);
            size_t got = storage_file_read(file, buf, (size_t)fsize);
            buf[got] = '\0';
        }
        storage_file_close(file);
    }
    storage_file_free(file);

    if(buf) {
        char* line = buf;
        while(*line) {
            char* nl = strchr(line, '\n');
            if(nl) *nl = '\0';
            size_t len = strlen(line);
            if(len > 0 && line[len - 1] == '\r') line[--len] = '\0';

            if(len == 7 && memcmp(line, "!icon=", 6) == 0) {
                uint8_t m = (uint8_t)(line[6] - '0');
                if(m < LoaderMenuExtIconCount) {
                    model->ext_icon_mode = (LoaderMenuExtIconMode)m;
                }
            } else if(len > 1 && line[0] == '@') {
                const char* path = line + 1;
                if(total + ext_count < LOADER_MENU_MAX_ITEMS &&
                   !main_menu_settings_has_ext_path(model, path) &&
                   main_menu_model_reserve(model, model->count + 1)) {
                    MainMenuEntry entry;
                    if(main_menu_settings_make_ext_entry(storage, path, &entry)) {
                        model->items[model->count++] = entry;
                        ext_count++;
                    }
                }
            } else if(len > 1 && (line[0] == '+' || line[0] == '-')) {
                const bool hidden = (line[0] == '-');
                const char* name = line + 1;
                for(size_t slot = 0; slot < total; slot++) {
                    if(!seen[slot] && strcmp(main_menu_settings_slot_name(slot), name) == 0) {
                        seen[slot] = true;
                        if(main_menu_model_reserve(model, model->count + 1)) {
                            const bool locked = (slot == settings_slot);
                            const char* slot_name = main_menu_settings_slot_name(slot);
                            model->items[model->count++] = (MainMenuEntry){
                                .kind = MainMenuEntryBuiltin,
                                .name = slot_name,
                                .icon = main_menu_settings_icon_for_name(slot_name),
                                .hidden = locked ? false : hidden,
                                .locked = locked,
                            };
                        }
                        break;
                    }
                }
            }

            if(!nl) break;
            line = nl + 1;
        }
        free(buf);
    }

    furi_record_close(RECORD_STORAGE);

    for(size_t slot = 0; slot < total; slot++) {
        if(!seen[slot] && main_menu_model_reserve(model, model->count + 1)) {
            const bool locked = (slot == settings_slot);
            const char* slot_name = main_menu_settings_slot_name(slot);
            model->items[model->count++] = (MainMenuEntry){
                .kind = MainMenuEntryBuiltin,
                .name = slot_name,
                .icon = main_menu_settings_icon_for_name(slot_name),
                .hidden = false,
                .locked = locked,
            };
        }
    }

    free(seen);
}

static void main_menu_settings_save(MainMenuSettingsApp* app) {
    FuriString* out = furi_string_alloc();

    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            furi_string_cat_printf(out, "!icon=%u\n", (unsigned)model->ext_icon_mode);
            for(size_t i = 0; i < model->count; i++) {
                const MainMenuEntry* item = &model->items[i];
                if(item->kind == MainMenuEntryExternal) {
                    furi_string_cat_printf(out, "@%s\n", item->path);
                } else if(item->kind == MainMenuEntryBuiltin) {
                    furi_string_cat_printf(
                        out, "%c%s\n", (item->hidden && !item->locked) ? '-' : '+', item->name);
                }
            }
        },
        false);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    const char* data = furi_string_get_cstr(out);
    const size_t size = furi_string_size(out);
    bool written = false;

    if(storage_file_open(file, MAIN_MENU_SETTINGS_TEMP_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        written = (storage_file_write(file, data, size) == size);
        storage_file_close(file);
    }

    if(written) {
        storage_common_remove(storage, MAIN_MENU_SETTINGS_PATH);
        if(storage_common_rename(storage, MAIN_MENU_SETTINGS_TEMP_PATH, MAIN_MENU_SETTINGS_PATH) !=
           FSE_OK) {
            FURI_LOG_E(TAG, "Failed to commit config");
        }
    } else {
        FURI_LOG_E(TAG, "Failed to write config");
        storage_common_remove(storage, MAIN_MENU_SETTINGS_TEMP_PATH);
    }

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    furi_string_free(out);
}

static void main_menu_settings_update_offset(MainMenuSettingsModel* model) {
    if(model->count <= VISIBLE_ITEMS) {
        model->list_offset = 0;
        return;
    }

    const size_t max_offset = model->count - VISIBLE_ITEMS;
    if(model->list_offset > max_offset) {
        model->list_offset = max_offset;
    }
    if(model->item_idx >= model->count - 1) {
        model->list_offset = max_offset;
    } else if(model->list_offset + 2 < model->item_idx) {
        model->list_offset = MIN(model->item_idx - 2, max_offset);
    } else if(model->item_idx < model->list_offset + 1) {
        model->list_offset = model->item_idx > 0 ? model->item_idx - 1 : 0;
    }
}

static void main_menu_settings_move_entry(MainMenuSettingsModel* model, size_t from, size_t to) {
    if(from == to || from < FIRST_APP_IDX || to < FIRST_APP_IDX || from >= model->count ||
       to >= model->count) {
        return;
    }
    MainMenuEntry moved = model->items[from];
    if(from < to) {
        memmove(&model->items[from], &model->items[from + 1], (to - from) * sizeof(MainMenuEntry));
    } else {
        memmove(&model->items[to + 1], &model->items[to], (from - to) * sizeof(MainMenuEntry));
    }
    model->items[to] = moved;
}

static void main_menu_settings_draw_frame(
    Canvas* canvas,
    uint8_t y,
    bool scrollbar,
    bool moving,
    uint8_t hold_progress) {
    const uint8_t x_offset = moving ? MOVE_OFFSET : 0;
    const uint8_t width = (scrollbar ? 122 : 127) - x_offset;

    canvas_set_color(canvas, ColorBlack);
    canvas_draw_box(canvas, x_offset, y, width, FRAME_HEIGHT);

    canvas_set_color(canvas, ColorWhite);
    canvas_draw_dot(canvas, x_offset, y);
    canvas_draw_dot(canvas, x_offset + 1, y);
    canvas_draw_dot(canvas, x_offset, y + 1);
    canvas_draw_dot(canvas, x_offset, y + 11);
    canvas_draw_dot(canvas, scrollbar ? 121 : 126, y);
    canvas_draw_dot(canvas, scrollbar ? 121 : 126, y + 11);

    if(hold_progress > 0) {
        const uint8_t max_bar_w = width - 4;
        const uint8_t bar_w = (max_bar_w * hold_progress) / 100U;
        if(bar_w > 0) {
            canvas_draw_line(canvas, x_offset + 2, y + 10, x_offset + 2 + bar_w - 1, y + 10);
        }
    }
}

static void main_menu_settings_draw_header(Canvas* canvas, MainMenuSettingsModel* model) {
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_icon(canvas, 0, 0, &I_Background_128x11);

    // Title pill (left)
    const uint8_t title_w = 56;
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_box(canvas, 0, 0, title_w, 13);

    canvas_set_color(canvas, ColorBlack);
    canvas_draw_rframe(canvas, 0, 0, title_w + 1, 13, 1);
    canvas_draw_line(canvas, title_w - 1, 1, title_w - 1, 11);
    canvas_draw_line(canvas, 1, 11, title_w - 1, 11);
    canvas_draw_str_aligned(canvas, title_w / 2, 9, AlignCenter, AlignBottom, "Main Menu");

    canvas_set_color(canvas, ColorWhite);
    canvas_draw_dot(canvas, title_w, 0);

    // Action/mode pill (right)
    if(model->moving) {
        canvas_set_color(canvas, ColorWhite);
        canvas_draw_box(canvas, 107, 0, 20, 13);

        canvas_set_color(canvas, ColorBlack);
        canvas_draw_rframe(canvas, 107, 0, 21, 13, 1);
        canvas_draw_line(canvas, 126, 1, 126, 11);
        canvas_draw_line(canvas, 108, 11, 126, 11);
        canvas_draw_icon(canvas, 110, 4, &I_ButtonUp_7x4);
        canvas_draw_icon(canvas, 117, 4, &I_ButtonDown_7x4);
    } else if(model->count > 0) {
        const MainMenuEntry* selected = &model->items[model->item_idx];
        if(selected->kind == MainMenuEntryMenuStyle || selected->kind == MainMenuEntryIconMode) {
            canvas_set_color(canvas, ColorWhite);
            canvas_draw_box(canvas, 107, 0, 20, 13);

            canvas_set_color(canvas, ColorBlack);
            canvas_draw_rframe(canvas, 107, 0, 21, 13, 1);
            canvas_draw_line(canvas, 126, 1, 126, 11);
            canvas_draw_line(canvas, 108, 11, 126, 11);
            canvas_draw_icon(canvas, 111, 2, &I_ButtonLeft_4x7);
            canvas_draw_icon(canvas, 119, 2, &I_ButtonRight_4x7);
        } else {
            const char* hint;
            if(selected->kind == MainMenuEntryAddExternal) {
                hint = "OK:Add";
            } else if(selected->kind == MainMenuEntryExternal) {
                hint = "Hold:Del";
            } else if(selected->locked) {
                hint = "OK:Move";
            } else if(selected->hidden) {
                hint = "Hold:Show";
            } else {
                hint = "Hold:Hide";
            }

            const uint8_t hint_w = canvas_string_width(canvas, hint) + 8;
            const uint8_t hint_x = 128 - hint_w;

            canvas_set_color(canvas, ColorWhite);
            canvas_draw_box(canvas, hint_x, 0, hint_w - 1, 13);

            canvas_set_color(canvas, ColorBlack);
            canvas_draw_rframe(canvas, hint_x, 0, hint_w, 13, 1);
            canvas_draw_line(canvas, 126, 1, 126, 11);
            canvas_draw_line(canvas, hint_x + 1, 11, 126, 11);
            canvas_draw_str_aligned(
                canvas, hint_x + (hint_w - 1) / 2, 9, AlignCenter, AlignBottom, hint);
        }
    }

    canvas_set_color(canvas, ColorWhite);
    canvas_draw_dot(canvas, 127, 0);
    canvas_set_color(canvas, ColorBlack);
}

static void main_menu_settings_draw_style_icon(Canvas* canvas, uint8_t x, uint8_t y) {
    canvas_draw_box(canvas, x + 1, y + 1, 3, 3);
    canvas_draw_box(canvas, x + 6, y + 1, 3, 3);
    canvas_draw_box(canvas, x + 1, y + 6, 3, 3);
    canvas_draw_box(canvas, x + 6, y + 6, 3, 3);
}

static void main_menu_settings_draw_scale_icon(Canvas* canvas, uint8_t x, uint8_t y) {
    canvas_draw_rframe(canvas, x, y, 10, 10, 1);
    canvas_draw_box(canvas, x + 3, y + 3, 4, 4);
}

static void main_menu_settings_draw_plus_icon(Canvas* canvas, uint8_t x, uint8_t y) {
    canvas_draw_box(canvas, x + 4, y + 1, 2, 8);
    canvas_draw_box(canvas, x + 1, y + 4, 8, 2);
}

static void main_menu_settings_draw_checkbox(Canvas* canvas, uint8_t x, uint8_t y, bool checked) {
    canvas_draw_frame(canvas, x, y, 7, 7);
    if(checked) {
        canvas_draw_line(canvas, x + 1, y + 3, x + 2, y + 4);
        canvas_draw_line(canvas, x + 2, y + 4, x + 5, y + 1);
    }
}

static void main_menu_settings_draw_callback(Canvas* canvas, void* _model) {
    MainMenuSettingsModel* model = _model;
    canvas_clear(canvas);

    main_menu_settings_draw_header(canvas, model);

    if(model->count == 0) {
        canvas_draw_str_aligned(canvas, 64, 40, AlignCenter, AlignCenter, "Empty");
        return;
    }

    const bool scrollbar = model->count > VISIBLE_ITEMS;
    const size_t rows = MIN(model->count, VISIBLE_ITEMS);
    const uint8_t right_edge = scrollbar ? 120 : 125;

    const bool has_sep = (model->list_offset < 2);
    for(size_t i = 0; i < rows; i++) {
        const size_t idx = model->list_offset + i;
        if(idx >= model->count) break;

        const MainMenuEntry* item = &model->items[idx];
        const bool selected = (idx == model->item_idx);
        const uint8_t x_offset = (model->moving && selected) ? MOVE_OFFSET : 0;
        uint8_t row_y;
        if(has_sep) {
            if(idx < 2) {
                row_y = 14 + i * FRAME_HEIGHT;
            } else {
                if(idx == 2) {
                    const uint8_t sep_y = 14 + i * FRAME_HEIGHT;
                    canvas_set_color(canvas, ColorBlack);
                    for(uint8_t sx = 2; sx <= right_edge; sx += 2) {
                        canvas_draw_dot(canvas, sx, sep_y);
                    }
                }
                row_y = 16 + i * FRAME_HEIGHT;
            }
        } else {
            row_y = 15 + i * FRAME_HEIGHT;
        }

        size_t scroll_counter = 0;
        if(selected) {
            main_menu_settings_draw_frame(
                canvas,
                row_y,
                scrollbar,
                model->moving,
                model->holding_ok ? model->hold_progress : 0);
            if(item->kind == MainMenuEntryExternal && model->scroll_counter >= SCROLL_DELAY) {
                scroll_counter = model->scroll_counter - SCROLL_DELAY;
            }
        } else {
            canvas_set_color(canvas, ColorBlack);
        }

        const uint8_t icon_y = row_y + 1;
        const uint8_t text_y = row_y + 9;
        const uint8_t badge_w = (item->kind == MainMenuEntryExternal) ? 18 : 10;

        if(item->kind == MainMenuEntryMenuStyle) {
            main_menu_settings_draw_style_icon(canvas, 2 + x_offset, icon_y);
        } else if(item->kind == MainMenuEntryIconMode) {
            main_menu_settings_draw_scale_icon(canvas, 2 + x_offset, icon_y);
        } else if(item->kind == MainMenuEntryAddExternal) {
            main_menu_settings_draw_plus_icon(canvas, 2 + x_offset, icon_y);
        } else if(item->custom_icon) {
            canvas_draw_bitmap(canvas, 2 + x_offset, icon_y, 10, 10, item->custom_icon);
        } else if(item->icon) {
            canvas_draw_icon(canvas, 2 + x_offset, icon_y, item->icon);
        }

        uint8_t label_x = 15 + x_offset;
        if(idx >= FIRST_APP_IDX) {
            char pos_str[16];
            snprintf(pos_str, sizeof(pos_str), "%zu. ", idx - FIRST_APP_IDX + 1);
            canvas_draw_str(canvas, label_x, text_y, pos_str);
            label_x += canvas_string_width(canvas, pos_str);
        }

        const uint8_t max_label_w =
            (right_edge > badge_w + label_x) ? (right_edge - badge_w - label_x) : 0;

        if(item->kind == MainMenuEntryExternal) {
            elements_scrollable_text_line_str(
                canvas, label_x, text_y, max_label_w, item->name, scroll_counter, !selected, false);
        } else {
            canvas_draw_str(canvas, label_x, text_y, item->name);
        }

        if(item->kind == MainMenuEntryMenuStyle) {
            const char* style_name = "Default";
            if(model->style_idx > 0 && model->style_idx <= model->styles_count) {
                style_name = furi_string_get_cstr(model->styles[model->style_idx - 1].name);
            } else if(model->menu_style[0]) {
                style_name = model->styles_loaded ? "Missing" : "Unknown";
            }
            const uint8_t val_w = canvas_string_width(canvas, style_name);
            canvas_draw_icon(canvas, right_edge - 3, icon_y + 2, &I_ButtonRightSmall_3x5);
            canvas_draw_str_aligned(
                canvas, right_edge - 5, text_y, AlignRight, AlignBottom, style_name);
            canvas_draw_icon(
                canvas, right_edge - 5 - val_w - 5, icon_y + 2, &I_ButtonLeftSmall_3x5);
        } else if(item->kind == MainMenuEntryIconMode) {
            const char* mode_name = main_menu_ext_icon_names[model->ext_icon_mode];
            const uint8_t val_w = canvas_string_width(canvas, mode_name);
            canvas_draw_icon(canvas, right_edge - 3, icon_y + 2, &I_ButtonRightSmall_3x5);
            canvas_draw_str_aligned(
                canvas, right_edge - 5, text_y, AlignRight, AlignBottom, mode_name);
            canvas_draw_icon(
                canvas, right_edge - 5 - val_w - 5, icon_y + 2, &I_ButtonLeftSmall_3x5);
        } else if(item->kind == MainMenuEntryAddExternal) {
            canvas_draw_icon(canvas, right_edge - 5, icon_y + 1, &I_ButtonRight_4x7);
        } else if(item->kind == MainMenuEntryExternal) {
            canvas_draw_str_aligned(canvas, right_edge, text_y, AlignRight, AlignBottom, "EXT");
        } else if(item->locked) {
            canvas_draw_icon(canvas, right_edge - 7, icon_y + 1, &I_Lock_7x8);
        } else {
            main_menu_settings_draw_checkbox(canvas, right_edge - 7, icon_y + 1, !item->hidden);
        }
    }

    if(scrollbar) {
        canvas_set_color(canvas, ColorBlack);
        elements_scrollbar_pos(canvas, 126, 15, 49, model->item_idx, model->count);
    }
}

static bool main_menu_settings_fap_item_callback(
    FuriString* file_path,
    void* context,
    uint8_t** icon_ptr,
    FuriString* item_name) {
    UNUSED(context);
    Storage* storage = furi_record_open(RECORD_STORAGE);
    bool success = flipper_application_load_name_and_icon(file_path, storage, icon_ptr, item_name);
    furi_record_close(RECORD_STORAGE);
    return success;
}

static void main_menu_settings_show_limit_error(MainMenuSettingsApp* app) {
    notification_message(app->notifications, &sequence_error);

    DialogMessage* msg = dialog_message_alloc();
    dialog_message_set_icon(msg, NULL, 0, 0);
    dialog_message_set_header(msg, "Limit Reached", 64, 0, AlignCenter, AlignTop);
    dialog_message_set_text(
        msg, "Max 40 apps allowed.\nRemove an app first.", 64, 31, AlignCenter, AlignCenter);
    dialog_message_set_buttons(msg, NULL, "OK", NULL);
    dialog_message_show(app->dialogs, msg);
    dialog_message_free(msg);
}

static void main_menu_settings_add_external(MainMenuSettingsApp* app) {
    size_t app_count = 0;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        { app_count = model->count > FIRST_APP_IDX ? model->count - FIRST_APP_IDX : 0; },
        false);

    if(app_count >= LOADER_MENU_MAX_ITEMS) {
        main_menu_settings_show_limit_error(app);
        return;
    }

    FuriString* selected_path = furi_string_alloc_set_str(EXT_PATH("apps"));
    const DialogsFileBrowserOptions browser_options = {
        .extension = ".fap",
        .icon = &I_unknown_10px,
        .skip_assets = true,
        .hide_ext = true,
        .item_loader_callback = main_menu_settings_fap_item_callback,
        .item_loader_context = app,
        .base_path = EXT_PATH("apps"),
    };

    if(dialog_file_browser_show(app->dialogs, selected_path, selected_path, &browser_options)) {
        const char* path = furi_string_get_cstr(selected_path);
        bool added = false;

        Storage* storage = furi_record_open(RECORD_STORAGE);
        MainMenuEntry new_entry;
        bool valid = main_menu_settings_make_ext_entry(storage, path, &new_entry);
        furi_record_close(RECORD_STORAGE);

        if(valid) {
            with_view_model(
                app->view,
                MainMenuSettingsModel * model,
                {
                    size_t existing = model->count;
                    for(size_t i = 0; i < model->count; i++) {
                        if(model->items[i].kind == MainMenuEntryExternal &&
                           strcmp(model->items[i].path, path) == 0) {
                            existing = i;
                            break;
                        }
                    }

                    if(existing < model->count) {
                        main_menu_entry_clear(&new_entry);
                        model->item_idx = existing;
                        model->scroll_counter = 0;
                        main_menu_settings_update_offset(model);
                    } else if(main_menu_model_reserve(model, model->count + 1)) {
                        const size_t insert_at = model->count > FIRST_APP_IDX ? FIRST_APP_IDX :
                                                                                model->count;
                        memmove(
                            &model->items[insert_at + 1],
                            &model->items[insert_at],
                            (model->count - insert_at) * sizeof(MainMenuEntry));
                        model->items[insert_at] = new_entry;
                        model->count++;
                        model->item_idx = insert_at;
                        model->scroll_counter = 0;
                        main_menu_settings_update_offset(model);
                        added = true;
                    } else {
                        main_menu_entry_clear(&new_entry);
                    }
                },
                true);

            if(added) {
                main_menu_settings_save(app);
            }
        }
    }

    furi_string_free(selected_path);
}

static void main_menu_settings_cancel_hold(MainMenuSettingsApp* app, bool* was_holding) {
    bool holding = false;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            if(model->holding_ok) {
                model->holding_ok = false;
                model->hold_progress = 0;
                holding = true;
            }
        },
        holding);
    if(holding) {
        furi_timer_stop(app->hold_timer);
    }
    if(was_holding) *was_holding = holding;
}

static void main_menu_settings_hold_timer_cb(void* context) {
    MainMenuSettingsApp* app = context;
    bool stop_timer = false;
    bool completed = false;
    bool redraw = false;

    const uint32_t delay_ticks = furi_ms_to_ticks(HOLD_DELAY_MS);
    const uint32_t dur_ticks = furi_ms_to_ticks(HOLD_DURATION_MS);
    const uint32_t now = furi_get_tick();

    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            if(!model->holding_ok || model->moving || model->item_idx >= model->count) {
                model->holding_ok = false;
                model->hold_progress = 0;
                stop_timer = true;
            } else {
                const uint32_t elapsed = now - model->hold_start_tick;
                if(elapsed >= dur_ticks) {
                    MainMenuEntry* item = &model->items[model->item_idx];
                    if(item->kind == MainMenuEntryExternal) {
                        main_menu_entry_clear(item);
                        memmove(
                            &model->items[model->item_idx],
                            &model->items[model->item_idx + 1],
                            (model->count - model->item_idx - 1) * sizeof(MainMenuEntry));
                        model->count--;
                        if(model->item_idx >= model->count && model->count > 0) {
                            model->item_idx = model->count - 1;
                        }
                        model->scroll_counter = 0;
                        main_menu_settings_update_offset(model);
                        completed = true;
                    } else if(item->kind == MainMenuEntryBuiltin && !item->locked) {
                        item->hidden = !item->hidden;
                        completed = true;
                    }
                    model->holding_ok = false;
                    model->hold_progress = 0;
                    stop_timer = true;
                    redraw = true;
                } else if(elapsed >= delay_ticks) {
                    uint8_t progress =
                        (uint8_t)(((elapsed - delay_ticks) * 100U) / (dur_ticks - delay_ticks));
                    if(progress < 1) progress = 1;
                    if(progress != model->hold_progress) {
                        model->hold_progress = progress;
                        redraw = true;
                    }
                }
            }
        },
        redraw);

    if(stop_timer) {
        furi_timer_stop(app->hold_timer);
    }
    if(completed) {
        view_dispatcher_send_custom_event(app->view_dispatcher, MainMenuSettingsEventSaveFeedback);
    }
}

static bool main_menu_settings_input_callback(InputEvent* event, void* context) {
    MainMenuSettingsApp* app = context;
    bool consumed = false;
    bool send_event = false;
    bool start_hold = false;
    bool stop_hold = false;
    MainMenuSettingsEvent custom_event = MainMenuSettingsEventSave;

    if((event->key == InputKeyUp || event->key == InputKeyDown) &&
       (event->type == InputTypeShort || event->type == InputTypeRepeat)) {
        consumed = true;
        main_menu_settings_cancel_hold(app, NULL);
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(model->moving) {
                    if(model->count > FIRST_APP_IDX + 1) {
                        const size_t old_idx = model->item_idx;
                        size_t new_idx;
                        if(event->key == InputKeyUp) {
                            new_idx = old_idx > FIRST_APP_IDX ? old_idx - 1 : model->count - 1;
                        } else {
                            new_idx = old_idx + 1 < model->count ? old_idx + 1 : FIRST_APP_IDX;
                        }
                        main_menu_settings_move_entry(model, old_idx, new_idx);
                        model->item_idx = new_idx;
                        model->scroll_counter = 0;
                        main_menu_settings_update_offset(model);
                    }
                } else if(model->count > 1) {
                    if(event->key == InputKeyUp) {
                        model->item_idx = model->item_idx > 0 ? model->item_idx - 1 :
                                                                model->count - 1;
                    } else {
                        model->item_idx = (model->item_idx + 1) % model->count;
                    }
                    model->scroll_counter = 0;
                    main_menu_settings_update_offset(model);
                }
            },
            true);
    } else if(
        (event->key == InputKeyLeft || event->key == InputKeyRight) &&
        (event->type == InputTypeShort || event->type == InputTypeRepeat)) {
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(!model->moving && model->item_idx < model->count) {
                    const MainMenuEntryKind kind = model->items[model->item_idx].kind;
                    if(kind == MainMenuEntryMenuStyle) {
                        const size_t total_styles = model->styles_count + 1;
                        if(event->key == InputKeyLeft) {
                            model->style_idx = model->style_idx > 0 ? model->style_idx - 1 :
                                                                      total_styles - 1;
                        } else {
                            model->style_idx = (model->style_idx + 1) % total_styles;
                        }
                        if(model->style_idx == 0) {
                            model->menu_style[0] = '\0';
                        } else {
                            strlcpy(
                                model->menu_style,
                                furi_string_get_cstr(model->styles[model->style_idx - 1].file),
                                sizeof(model->menu_style));
                        }
                        consumed = true;
                        send_event = true;
                        custom_event = MainMenuSettingsEventSaveStyle;
                    } else if(kind == MainMenuEntryIconMode) {
                        if(event->key == InputKeyLeft) {
                            model->ext_icon_mode = model->ext_icon_mode > 0 ?
                                                       model->ext_icon_mode - 1 :
                                                       LoaderMenuExtIconCount - 1;
                        } else {
                            model->ext_icon_mode =
                                (model->ext_icon_mode + 1) % LoaderMenuExtIconCount;
                        }
                        consumed = true;
                        send_event = true;
                        custom_event = MainMenuSettingsEventSave;
                    }
                }
            },
            consumed);
    } else if(event->key == InputKeyOk && event->type == InputTypePress) {
        consumed = true;
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(!model->moving && model->item_idx < model->count) {
                    const MainMenuEntry* item = &model->items[model->item_idx];
                    if(item->kind == MainMenuEntryExternal ||
                       (item->kind == MainMenuEntryBuiltin && !item->locked)) {
                        model->holding_ok = true;
                        model->hold_start_tick = furi_get_tick();
                        model->hold_progress = 0;
                        start_hold = true;
                    }
                }
            },
            false);
    } else if(event->key == InputKeyOk && event->type == InputTypeRelease) {
        consumed = true;
        main_menu_settings_cancel_hold(app, NULL);
    } else if(event->key == InputKeyOk && event->type == InputTypeShort) {
        consumed = true;
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(model->holding_ok) {
                    model->holding_ok = false;
                    model->hold_progress = 0;
                    stop_hold = true;
                }
                if(model->item_idx < model->count) {
                    const MainMenuEntry* item = &model->items[model->item_idx];
                    if(item->kind == MainMenuEntryMenuStyle) {
                        const size_t total_styles = model->styles_count + 1;
                        model->style_idx = (model->style_idx + 1) % total_styles;
                        if(model->style_idx == 0) {
                            model->menu_style[0] = '\0';
                        } else {
                            strlcpy(
                                model->menu_style,
                                furi_string_get_cstr(model->styles[model->style_idx - 1].file),
                                sizeof(model->menu_style));
                        }
                        send_event = true;
                        custom_event = MainMenuSettingsEventSaveStyle;
                    } else if(item->kind == MainMenuEntryIconMode) {
                        model->ext_icon_mode = (model->ext_icon_mode + 1) % LoaderMenuExtIconCount;
                        send_event = true;
                        custom_event = MainMenuSettingsEventSave;
                    } else if(item->kind == MainMenuEntryAddExternal) {
                        send_event = true;
                        custom_event = MainMenuSettingsEventAddExternal;
                    } else if(model->moving) {
                        model->moving = false;
                        if(model->item_idx != model->move_origin_idx) {
                            send_event = true;
                            custom_event = MainMenuSettingsEventSave;
                        }
                    } else {
                        model->moving = true;
                        model->move_origin_idx = model->item_idx;
                    }
                    model->scroll_counter = 0;
                }
            },
            true);
    } else if(event->key == InputKeyOk && event->type == InputTypeLong) {
        consumed = true;
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(model->moving) {
                    model->moving = false;
                    if(model->item_idx != model->move_origin_idx) {
                        send_event = true;
                        custom_event = MainMenuSettingsEventSave;
                    }
                } else if(model->item_idx < model->count) {
                    const MainMenuEntry* item = &model->items[model->item_idx];
                    if(item->kind == MainMenuEntryBuiltin && item->locked) {
                        send_event = true;
                        custom_event = MainMenuSettingsEventLocked;
                    }
                }
            },
            true);
    } else if(
        event->key == InputKeyBack &&
        (event->type == InputTypeShort || event->type == InputTypeLong)) {
        main_menu_settings_cancel_hold(app, NULL);
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(model->moving) {
                    main_menu_settings_move_entry(model, model->item_idx, model->move_origin_idx);
                    model->item_idx = model->move_origin_idx;
                    model->moving = false;
                    model->scroll_counter = 0;
                    main_menu_settings_update_offset(model);
                    consumed = true;
                }
            },
            consumed);
    }

    if(stop_hold) {
        furi_timer_stop(app->hold_timer);
    }
    if(start_hold) {
        furi_timer_start(app->hold_timer, furi_ms_to_ticks(HOLD_TICK_MS));
    }
    if(send_event) {
        view_dispatcher_send_custom_event(app->view_dispatcher, custom_event);
    }

    return consumed;
}

static bool main_menu_settings_custom_event_callback(void* context, uint32_t event) {
    MainMenuSettingsApp* app = context;
    switch(event) {
    case MainMenuSettingsEventSave:
        main_menu_settings_save(app);
        return true;
    case MainMenuSettingsEventSaveFeedback:
        main_menu_settings_save(app);
        notification_message(app->notifications, &sequence_single_vibro);
        return true;
    case MainMenuSettingsEventSaveStyle:
        main_menu_settings_save_style(app);
        return true;
    case MainMenuSettingsEventLocked:
        notification_message(app->notifications, &sequence_error);
        return true;
    case MainMenuSettingsEventAddExternal:
        main_menu_settings_add_external(app);
        return true;
    default:
        return false;
    }
}

static uint32_t main_menu_settings_previous_callback(void* context) {
    UNUSED(context);
    return VIEW_NONE;
}

static void main_menu_settings_scroll_timer_cb(void* context) {
    MainMenuSettingsApp* app = context;
    bool redraw = false;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            if(model->item_idx < model->count &&
               model->items[model->item_idx].kind == MainMenuEntryExternal) {
                model->scroll_counter++;
                redraw = true;
            }
        },
        redraw);
}

static void main_menu_settings_enter_callback(void* context) {
    MainMenuSettingsApp* app = context;
    with_view_model(
        app->view, MainMenuSettingsModel * model, { model->scroll_counter = 0; }, true);
    furi_timer_start(app->scroll_timer, furi_ms_to_ticks(SCROLL_INTERVAL));
}

static void main_menu_settings_exit_callback(void* context) {
    MainMenuSettingsApp* app = context;
    furi_timer_stop(app->scroll_timer);
    furi_timer_stop(app->hold_timer);
}

static MainMenuSettingsApp* main_menu_settings_app_alloc(void) {
    MainMenuSettingsApp* app = malloc(sizeof(MainMenuSettingsApp));
    app->gui = furi_record_open(RECORD_GUI);
    app->dialogs = furi_record_open(RECORD_DIALOGS);
    app->notifications = furi_record_open(RECORD_NOTIFICATION);

    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(
        app->view_dispatcher, main_menu_settings_custom_event_callback);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_show_loading(app->view_dispatcher);

    app->view = view_alloc();
    view_allocate_model(app->view, ViewModelTypeLocking, sizeof(MainMenuSettingsModel));
    view_set_context(app->view, app);
    view_set_draw_callback(app->view, main_menu_settings_draw_callback);
    view_set_input_callback(app->view, main_menu_settings_input_callback);
    view_set_enter_callback(app->view, main_menu_settings_enter_callback);
    view_set_exit_callback(app->view, main_menu_settings_exit_callback);
    view_set_previous_callback(app->view, main_menu_settings_previous_callback);

    app->scroll_timer =
        furi_timer_alloc(main_menu_settings_scroll_timer_cb, FuriTimerTypePeriodic, app);
    app->hold_timer =
        furi_timer_alloc(main_menu_settings_hold_timer_cb, FuriTimerTypePeriodic, app);

    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            memset(model, 0, sizeof(MainMenuSettingsModel));
            main_menu_settings_styles_load(model);
            main_menu_settings_load(model);
        },
        true);

    view_dispatcher_add_view(app->view_dispatcher, MainMenuSettingsViewList, app->view);
    view_dispatcher_switch_to_view(app->view_dispatcher, MainMenuSettingsViewList);

    return app;
}

static void main_menu_settings_app_free(MainMenuSettingsApp* app) {
    furi_assert(app);

    view_dispatcher_remove_view(app->view_dispatcher, MainMenuSettingsViewList);
    view_dispatcher_free(app->view_dispatcher);

    furi_timer_free(app->hold_timer);
    furi_timer_free(app->scroll_timer);

    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            main_menu_settings_styles_free(model);
            for(size_t i = 0; i < model->count; i++) {
                main_menu_entry_clear(&model->items[i]);
            }
            free(model->items);
            model->items = NULL;
            model->count = 0;
            model->capacity = 0;
        },
        false);

    view_free(app->view);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_DIALOGS);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t main_menu_settings_app(void* p) {
    UNUSED(p);
    MainMenuSettingsApp* app = main_menu_settings_app_alloc();
    view_dispatcher_run(app->view_dispatcher);
    main_menu_settings_app_free(app);
    return 0;
}
