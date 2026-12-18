#include <furi.h>
#include <gui/gui.h>
#include <gui/view.h>
#include <gui/view_dispatcher.h>
#include <gui/elements.h>
#include <dialogs/dialogs.h>
#include <storage/storage.h>
#include <toolbox/compress.h>
#include <toolbox/path.h>
#include <flipper_application/flipper_application.h>
#include <loader/firmware_api/firmware_api.h>
#include <notification/notification_messages.h>
#include <desktop/desktop.h>
#include <desktop/desktop_settings.h>
#include <loader/loader_menu_config.h>
#include <assets_icons.h>
#include "main_menu_settings_icons.h"

#define TAG "MainMenuSettings"

#define FRAME_HEIGHT     12
#define VISIBLE_ITEMS    4U
#define MOVE_OFFSET      5U
#define ADD_ROW_IDX      2U // The Style and Ext Icon rows come first, then Add, then the apps
#define FIRST_APP_IDX    3U
#define SCROLL_INTERVAL  333 // The main menu's pace
#define SCROLL_DELAY     2 // Steps a long name stays still before it scrolls
#define HOLD_DELAY_MS    180U // No progress bar for a short press
#define HOLD_DURATION_MS 680U
#define HOLD_TICK_MS     30U

// A .fap icon in its manifest: 10x10 XBM, 2 bytes a row
#define FAP_ICON_SIZE  (10U)
#define FAP_ICON_BYTES (FAP_ICON_SIZE * 2U)

#define MENU_STYLE_SIZE sizeof(((DesktopSettings*)0)->menu_style)

// How a pinned .fap's 10x10 icon fills its 14x14 main menu slot; saved as the `!icon=` digit
typedef enum {
    MainMenuIconModeZoom, // Nearest neighbour
    MainMenuIconModeSmooth, // A pixel is set when the source covers half of it
    MainMenuIconModeFrame, // Unscaled, centred, in a 1 px rounded frame
    MainMenuIconModeNative, // Unscaled, centred
    MainMenuIconModeCount,
} MainMenuIconMode;

static const char* const main_menu_icon_mode_names[] = {
    [MainMenuIconModeZoom] = "Zoom",
    [MainMenuIconModeSmooth] = "Smooth",
    [MainMenuIconModeFrame] = "Frame",
    [MainMenuIconModeNative] = "10px",
};
static_assert(COUNT_OF(main_menu_icon_mode_names) == MainMenuIconModeCount, "Name every mode");
static_assert(MainMenuIconModeCount <= 10, "The mode is saved as one digit");

typedef enum {
    MainMenuSettingsViewList,
} MainMenuSettingsView;

typedef enum {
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
    uint8_t* fap_icon; // External: the decoded manifest icon after an uncompressed frame header
    uint8_t* cached_icon; // External that cannot be read: the layout file's icon, saved back as is
    bool missing; // External that cannot be read, kept so that a save does not drop it
    bool hidden;
    bool locked;
} MainMenuEntry;

typedef struct {
    MainMenuEntry* items;
    size_t count;
    size_t item_idx;
    size_t list_offset;
    size_t move_origin_idx;
    size_t scroll_counter;
    bool moving;
    bool holding_ok;
    uint32_t hold_start_tick;
    uint8_t hold_progress; // 0 whenever holding_ok is clear
    MainMenuIconMode icon_mode;
    bool layout_changed;
    MainMenuStyleEntry* styles;
    size_t styles_count;
    size_t style_idx; // 0 = Default or a style not in the list, else styles[style_idx - 1]
    bool styles_loaded; // The scan got to the end, so a style not in the list really is missing
    char menu_style[MENU_STYLE_SIZE];
} MainMenuSettingsModel;

typedef struct {
    Gui* gui;
    DialogsApp* dialogs;
    NotificationApp* notifications;
    ViewDispatcher* view_dispatcher;
    View* view;
    FuriTimer* scroll_timer;
    FuriTimer* hold_timer;
    Compress* compress;
    bool layout_read;
    char loaded_style[MENU_STYLE_SIZE];
} MainMenuSettingsApp;

typedef struct {
    MainMenuSettingsApp* app;
    MainMenuSettingsModel* model;
    Storage* storage;
} MainMenuSettingsLoad;

static void main_menu_entry_clear(MainMenuEntry* entry) {
    free(entry->owned_name);
    free(entry->path);
    free(entry->fap_icon);
    free(entry->cached_icon);
    memset(entry, 0, sizeof(MainMenuEntry));
}

static size_t main_menu_settings_capacity(void) {
    return FIRST_APP_IDX + MAX(loader_menu_config_slot_count(), LOADER_MENU_CONFIG_MAX_ITEMS);
}

static MainMenuEntry* main_menu_settings_append(MainMenuSettingsModel* model) {
    furi_check(model->count < main_menu_settings_capacity());
    return &model->items[model->count++];
}

static size_t
    main_menu_settings_find_pinned(const MainMenuSettingsModel* model, const char* path) {
    for(size_t i = FIRST_APP_IDX; i < model->count; i++) {
        if(model->items[i].kind == MainMenuEntryExternal &&
           strcmp(model->items[i].path, path) == 0) {
            return i;
        }
    }
    return model->count;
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
    if(strcmp(name, LOADER_MENU_CONFIG_SETTINGS_NAME) == 0) return &I_settings_10px;
    return &I_Apps_10px;
}

// compress_decode reports a broken icon, where compress_icon_decode would crash on it
static uint8_t* main_menu_settings_decode_icon(Compress* compress, uint8_t* raw) {
    // Header, the icon, and the slack heatshrink's poller wants
    uint8_t* icon = malloc(1 + FAP_ICON_BYTES + 4);
    const size_t packed = raw[2] | (raw[3] << 8);
    size_t decoded = 0;
    bool ok = false;
    if(raw[0] == 0) {
        memcpy(&icon[1], &raw[1], FAP_ICON_BYTES);
        ok = true;
    } else if(raw[0] == 1 && packed <= FAP_MANIFEST_MAX_ICON_SIZE - 4) {
        ok = compress_decode(compress, raw, 4 + packed, &icon[1], FAP_ICON_BYTES + 4, &decoded) &&
             decoded == FAP_ICON_BYTES;
    }
    if(!ok) {
        free(icon);
        return NULL;
    }
    icon[0] = 0; // Uncompressed, for canvas_draw_bitmap
    return icon;
}

// An API mismatch still leaves a valid manifest, and the loader runs such an app after asking
static bool
    main_menu_settings_read_fap(MainMenuSettingsApp* app, Storage* storage, MainMenuEntry* entry) {
    FlipperApplication* fap = flipper_application_alloc(storage, firmware_api_interface);
    const FlipperApplicationPreloadStatus status =
        flipper_application_preload_manifest(fap, entry->path);
    const bool read = status == FlipperApplicationPreloadStatusSuccess ||
                      status == FlipperApplicationPreloadStatusApiTooOld ||
                      status == FlipperApplicationPreloadStatusApiTooNew;
    if(read) {
        const FlipperApplicationManifest* manifest = flipper_application_get_manifest(fap);
        char name[FAP_MANIFEST_MAX_APP_NAME_LENGTH + 1] = {0};
        memcpy(name, manifest->name, FAP_MANIFEST_MAX_APP_NAME_LENGTH);
        if(name[0]) entry->owned_name = strdup(name);
        if(manifest->has_icon) {
            uint8_t raw[FAP_MANIFEST_MAX_ICON_SIZE];
            memcpy(raw, manifest->icon, sizeof(raw));
            entry->fap_icon = main_menu_settings_decode_icon(app->compress, raw);
        }
    } else {
        FURI_LOG_W(
            TAG,
            "Cannot read %s: %s",
            entry->path,
            flipper_application_preload_status_to_string(status));
    }
    flipper_application_free(fap);
    return read;
}

// A .fap that cannot be read keeps the name and icon the layout file cached for it
static void main_menu_settings_make_pinned(
    MainMenuSettingsApp* app,
    Storage* storage,
    const char* path,
    const char* cached_name,
    const uint8_t* cached_icon,
    MainMenuEntry* entry) {
    *entry = (MainMenuEntry){.kind = MainMenuEntryExternal, .path = strdup(path)};
    if(!main_menu_settings_read_fap(app, storage, entry)) {
        entry->missing = true;
        if(cached_name[0]) entry->owned_name = strdup(cached_name);
        if(cached_icon) {
            entry->cached_icon = malloc(LOADER_MENU_CONFIG_ICON_BYTES);
            memcpy(entry->cached_icon, cached_icon, LOADER_MENU_CONFIG_ICON_BYTES);
        }
    }
    if(!entry->owned_name) {
        FuriString* name = furi_string_alloc();
        path_extract_filename_no_ext(path, name);
        entry->owned_name = strdup(furi_string_get_cstr(name));
        furi_string_free(name);
    }
    entry->name = entry->owned_name;
    if(!entry->fap_icon) entry->icon = &I_unknown_10px;
}

static void main_menu_settings_add_config_item(const LoaderMenuConfigItem* item, void* context) {
    MainMenuSettingsLoad* load = context;
    MainMenuEntry* entry = main_menu_settings_append(load->model);
    if(item->path) {
        main_menu_settings_make_pinned(
            load->app, load->storage, item->path, item->name, item->icon, entry);
    } else {
        *entry = (MainMenuEntry){
            .kind = MainMenuEntryBuiltin,
            .name = item->name,
            .icon = main_menu_settings_icon_for_name(item->name),
            .hidden = item->hidden,
            .locked = item->locked,
        };
    }
}

static bool main_menu_settings_load(MainMenuSettingsApp* app, MainMenuSettingsModel* model) {
    model->items = malloc(main_menu_settings_capacity() * sizeof(MainMenuEntry));
    model->items[model->count++] =
        (MainMenuEntry){.kind = MainMenuEntryMenuStyle, .name = "Style"};
    model->items[model->count++] =
        (MainMenuEntry){.kind = MainMenuEntryIconMode, .name = "Ext Icon"};
    model->items[model->count++] =
        (MainMenuEntry){.kind = MainMenuEntryAddExternal, .name = "Add external app"};

    Storage* storage = furi_record_open(RECORD_STORAGE);
    MainMenuSettingsLoad load = {.app = app, .model = model, .storage = storage};
    uint8_t icon_mode = 0;
    const bool read =
        loader_menu_config_load(storage, main_menu_settings_add_config_item, &load, &icon_mode);
    furi_record_close(RECORD_STORAGE);

    model->icon_mode = icon_mode < MainMenuIconModeCount ? icon_mode : MainMenuIconModeZoom;
    return read;
}

static bool main_menu_icon_pixel(const uint8_t* xbm, uint8_t x, uint8_t y) {
    return xbm[y * 2U + x / 8U] & (1U << (x % 8U));
}

static void main_menu_icon_set_pixel(uint8_t* xbm, uint8_t x, uint8_t y) {
    xbm[y * 2U + x / 8U] |= 1U << (x % 8U);
}

// Renders here, so that the main menu reads a finished 14x14 icon and never parses an ELF
static void
    main_menu_settings_render_icon(const uint8_t* src, uint8_t* dst, MainMenuIconMode mode) {
    const uint8_t size = LOADER_MENU_CONFIG_ICON_SIZE;
    memset(dst, 0, LOADER_MENU_CONFIG_ICON_BYTES);
    if(mode == MainMenuIconModeSmooth) {
        // On a grid of 1/140ths a source pixel spans 14 units and a menu pixel 10
        for(uint8_t dy = 0; dy < size; dy++) {
            const uint8_t y0 = dy * FAP_ICON_SIZE;
            for(uint8_t dx = 0; dx < size; dx++) {
                const uint8_t x0 = dx * FAP_ICON_SIZE;
                uint8_t area = 0;
                for(uint8_t sy = y0 / size; sy <= (y0 + FAP_ICON_SIZE - 1) / size; sy++) {
                    const uint8_t h =
                        MIN(y0 + FAP_ICON_SIZE, (sy + 1U) * size) - MAX(y0, sy * size);
                    for(uint8_t sx = x0 / size; sx <= (x0 + FAP_ICON_SIZE - 1) / size; sx++) {
                        if(main_menu_icon_pixel(src, sx, sy)) {
                            area += h * (MIN(x0 + FAP_ICON_SIZE, (sx + 1U) * size) -
                                         MAX(x0, sx * size));
                        }
                    }
                }
                if(area >= FAP_ICON_SIZE * FAP_ICON_SIZE / 2)
                    main_menu_icon_set_pixel(dst, dx, dy);
            }
        }
    } else if(mode == MainMenuIconModeZoom) {
        // Samples the source under each menu pixel's centre
        for(uint8_t dy = 0; dy < size; dy++) {
            for(uint8_t dx = 0; dx < size; dx++) {
                if(main_menu_icon_pixel(
                       src,
                       (dx * FAP_ICON_SIZE + FAP_ICON_SIZE / 2) / size,
                       (dy * FAP_ICON_SIZE + FAP_ICON_SIZE / 2) / size)) {
                    main_menu_icon_set_pixel(dst, dx, dy);
                }
            }
        }
    } else {
        const uint8_t margin = (size - FAP_ICON_SIZE) / 2;
        for(uint8_t sy = 0; sy < FAP_ICON_SIZE; sy++) {
            for(uint8_t sx = 0; sx < FAP_ICON_SIZE; sx++) {
                if(main_menu_icon_pixel(src, sx, sy)) {
                    main_menu_icon_set_pixel(dst, sx + margin, sy + margin);
                }
            }
        }
        if(mode == MainMenuIconModeFrame) {
            // Corners left clear, as a rounded frame
            for(uint8_t i = 1; i < size - 1; i++) {
                main_menu_icon_set_pixel(dst, i, 0);
                main_menu_icon_set_pixel(dst, i, size - 1);
                main_menu_icon_set_pixel(dst, 0, i);
                main_menu_icon_set_pixel(dst, size - 1, i);
            }
        }
    }
}

static void main_menu_settings_write_layout(const MainMenuSettingsModel* model, FuriString* out) {
    furi_string_printf(out, "!icon=%u\n", (unsigned)model->icon_mode);
    uint8_t rendered[LOADER_MENU_CONFIG_ICON_BYTES];
    for(size_t i = FIRST_APP_IDX; i < model->count; i++) {
        const MainMenuEntry* item = &model->items[i];
        if(item->kind == MainMenuEntryBuiltin) {
            furi_string_cat_printf(out, "%c%s\n", item->hidden ? '-' : '+', item->name);
            continue;
        }
        const uint8_t* icon = item->cached_icon;
        if(item->fap_icon) {
            main_menu_settings_render_icon(&item->fap_icon[1], rendered, model->icon_mode);
            icon = rendered;
        }
        furi_string_cat_printf(out, "@%s|", item->path);
        for(size_t b = 0; icon && b < LOADER_MENU_CONFIG_ICON_BYTES; b++) {
            furi_string_cat_printf(out, "%02X", icon[b]);
        }
        // The name runs to the end of the line
        furi_string_cat_printf(out, "|%.*s\n", (int)strcspn(item->name, "\r\n"), item->name);
    }
}

static bool main_menu_settings_save_layout(FuriString* layout) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    // A failed write leaves the old file; rename replaces it only with a complete one
    bool saved = false;
    if(storage_file_open(file, LOADER_MENU_CONFIG_TEMP_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        const size_t size = furi_string_size(layout);
        saved = storage_file_write(file, furi_string_get_cstr(layout), size) == size;
        // FatFS writes a file this small out only when it is closed
        saved = storage_file_close(file) && saved;
    }
    if(saved) {
        saved = storage_common_rename(
                    storage, LOADER_MENU_CONFIG_TEMP_PATH, LOADER_MENU_CONFIG_PATH) == FSE_OK;
    } else {
        storage_common_remove(storage, LOADER_MENU_CONFIG_TEMP_PATH);
    }
    if(!saved) FURI_LOG_E(TAG, "Cannot save %s", LOADER_MENU_CONFIG_PATH);

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    return saved;
}

static void main_menu_settings_save_style(const char* style) {
    Desktop* desktop = furi_record_open(RECORD_DESKTOP);
    DesktopSettings* settings = malloc(sizeof(DesktopSettings));
    desktop_api_get_settings(desktop, settings);
    strlcpy(settings->menu_style, style, sizeof(settings->menu_style));
    desktop_api_set_settings(desktop, settings);
    free(settings);
    furi_record_close(RECORD_DESKTOP);
}

static void main_menu_settings_show_message(
    MainMenuSettingsApp* app,
    const char* header,
    const char* text) {
    notification_message(app->notifications, &sequence_error);
    DialogMessage* message = dialog_message_alloc();
    dialog_message_set_header(message, header, 64, 0, AlignCenter, AlignTop);
    dialog_message_set_text(message, text, 64, 32, AlignCenter, AlignCenter);
    dialog_message_set_buttons(message, NULL, "OK", NULL);
    dialog_message_show(app->dialogs, message);
    dialog_message_free(message);
}

// Once, on the way out: the menu reads the layout only when it is shown again
static void main_menu_settings_save(MainMenuSettingsApp* app) {
    FuriString* layout = NULL;
    char style[MENU_STYLE_SIZE];
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            if(model->layout_changed) {
                layout = furi_string_alloc();
                main_menu_settings_write_layout(model, layout);
            }
            strlcpy(style, model->menu_style, sizeof(style));
        },
        false);

    if(strcmp(style, app->loaded_style) != 0) {
        main_menu_settings_save_style(style);
    }
    if(layout) {
        if(!main_menu_settings_save_layout(layout)) {
            main_menu_settings_show_message(
                app, "Not Saved", "Cannot write the menu\nlayout to the SD card.");
        }
        furi_string_free(layout);
    }
}

static void main_menu_settings_styles_free(MainMenuSettingsModel* model) {
    for(size_t i = 0; i < model->styles_count; i++) {
        furi_string_free(model->styles[i].file);
        furi_string_free(model->styles[i].name);
    }
    free(model->styles);
}

// Costs an SD manifest read per style plugin
static void main_menu_settings_styles_load(MainMenuSettingsModel* model) {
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
            // The directory holds every loader plugin, so filter on the menu style appid prefix
            furi_string_set_str(file_name, file);
            if(!furi_string_start_with_str(file_name, LOADER_MENU_STYLE_PREFIX) ||
               !furi_string_end_with_str(file_name, ".fal")) {
                continue;
            }
            // A style the settings cannot store, rather than something filtered out
            if(furi_string_size(file_name) >= sizeof(model->menu_style)) {
                FURI_LOG_W(TAG, "Menu style name too long, ignoring %s", file);
                continue;
            }
            furi_string_printf(path, "%s/%s", LOADER_MENU_STYLES_PATH, file);
            if(!flipper_application_load_name_and_icon(path, storage, &icon_ptr, name)) {
                FURI_LOG_W(TAG, "Skipping unreadable menu style %s", file);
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
        // storage_dir_read() ends the same way on the last entry and on an error: draining leaves
        // FSE_NOT_EXIST, and anything else means the card went away and the list is short
        FS_Error error = storage_file_get_error(dir);
        if(error == FSE_OK || error == FSE_NOT_EXIST) {
            model->styles_loaded = true;
        } else {
            FURI_LOG_W(
                TAG,
                "Scan of %s cut short after %zu: %s",
                LOADER_MENU_STYLES_PATH,
                model->styles_count,
                filesystem_api_error_get_desc(error));
        }
    } else {
        FURI_LOG_W(TAG, "Cannot open %s, no menu styles offered", LOADER_MENU_STYLES_PATH);
    }

    storage_dir_close(dir);
    storage_file_free(dir);
    furi_string_free(path);
    furi_string_free(name);
    furi_string_free(file_name);
    furi_record_close(RECORD_STORAGE);

    for(size_t i = 0; i < model->styles_count; i++) {
        if(furi_string_equal_str(model->styles[i].file, model->menu_style)) {
            model->style_idx = i + 1;
            break;
        }
    }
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

static void main_menu_settings_select(MainMenuSettingsModel* model, size_t idx) {
    model->item_idx = idx;
    model->scroll_counter = 0;
    main_menu_settings_update_offset(model);
}

static void main_menu_settings_move_entry(MainMenuSettingsModel* model, size_t from, size_t to) {
    if(from == to) return;
    MainMenuEntry moved = model->items[from];
    if(from < to) {
        memmove(&model->items[from], &model->items[from + 1], (to - from) * sizeof(MainMenuEntry));
    } else {
        memmove(&model->items[to + 1], &model->items[to], (from - to) * sizeof(MainMenuEntry));
    }
    model->items[to] = moved;
}

static void main_menu_settings_remove_entry(MainMenuSettingsModel* model, size_t idx) {
    main_menu_entry_clear(&model->items[idx]);
    memmove(
        &model->items[idx],
        &model->items[idx + 1],
        (model->count - idx - 1) * sizeof(MainMenuEntry));
    model->count--;
    main_menu_settings_select(model, MIN(model->item_idx, model->count - 1));
}

static void main_menu_settings_end_move(MainMenuSettingsModel* model) {
    model->moving = false;
    if(model->item_idx != model->move_origin_idx) model->layout_changed = true;
}

// Steps the Style or Ext Icon value
static void main_menu_settings_step_value(MainMenuSettingsModel* model, bool forward) {
    const MainMenuEntryKind kind = model->items[model->item_idx].kind;
    if(kind == MainMenuEntryMenuStyle) {
        // A failed scan lists nothing, and stepping would drop the configured style for Default
        if(!model->styles_loaded) return;
        const size_t total = model->styles_count + 1; // Plus Default
        model->style_idx = (model->style_idx + (forward ? 1 : total - 1)) % total;
        if(model->style_idx) {
            strlcpy(
                model->menu_style,
                furi_string_get_cstr(model->styles[model->style_idx - 1].file),
                sizeof(model->menu_style));
        } else {
            model->menu_style[0] = '\0';
        }
    } else if(kind == MainMenuEntryIconMode) {
        model->icon_mode =
            (model->icon_mode + (forward ? 1 : MainMenuIconModeCount - 1)) % MainMenuIconModeCount;
        model->layout_changed = true;
    }
}

static const char* main_menu_settings_style_name(const MainMenuSettingsModel* model) {
    if(model->style_idx) return furi_string_get_cstr(model->styles[model->style_idx - 1].name);
    if(!model->menu_style[0]) return "Default";
    // Missing only if the scan finished; after a failed one neither deleted nor built-in is known
    return model->styles_loaded ? "Missing" : "Unknown";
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

    const uint8_t bar_w = ((width - 4) * hold_progress) / 100U;
    if(bar_w > 0) {
        canvas_draw_line(canvas, x_offset + 2, y + 10, x_offset + 2 + bar_w - 1, y + 10);
    }
}

// A white tab on the header stripe
static void main_menu_settings_draw_pill(Canvas* canvas, uint8_t x, uint8_t width) {
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_box(canvas, x, 0, width - 1, 13);
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_rframe(canvas, x, 0, width, 13, 1);
    canvas_draw_line(canvas, x + width - 2, 1, x + width - 2, 11);
    canvas_draw_line(canvas, x + 1, 11, x + width - 2, 11);
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_dot(canvas, x + width - 1, 0);
    canvas_set_color(canvas, ColorBlack);
}

static void main_menu_settings_draw_header(Canvas* canvas, const MainMenuSettingsModel* model) {
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_icon(canvas, 0, 0, &I_Background_128x11);

    main_menu_settings_draw_pill(canvas, 0, 57);
    canvas_draw_str_aligned(canvas, 28, 9, AlignCenter, AlignBottom, "Main Menu");

    const MainMenuEntry* selected = &model->items[model->item_idx];
    if(model->moving) {
        main_menu_settings_draw_pill(canvas, 107, 21);
        canvas_draw_icon(canvas, 110, 4, &I_ButtonUp_7x4);
        canvas_draw_icon(canvas, 117, 4, &I_ButtonDown_7x4);
    } else if(selected->kind == MainMenuEntryMenuStyle || selected->kind == MainMenuEntryIconMode) {
        main_menu_settings_draw_pill(canvas, 107, 21);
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
        main_menu_settings_draw_pill(canvas, 128 - hint_w, hint_w);
        canvas_draw_str_aligned(
            canvas, 128 - hint_w + (hint_w - 1) / 2, 9, AlignCenter, AlignBottom, hint);
    }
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

    const bool scrollbar = model->count > VISIBLE_ITEMS;
    const uint8_t right_edge = scrollbar ? 120 : 125;
    // A dotted line parts the Style and Ext Icon rows from the rest while it is on screen
    const bool has_sep = model->list_offset < ADD_ROW_IDX;

    for(size_t i = 0; i < VISIBLE_ITEMS && model->list_offset + i < model->count; i++) {
        const size_t idx = model->list_offset + i;
        const MainMenuEntry* item = &model->items[idx];
        const bool selected = (idx == model->item_idx);
        const uint8_t x = 2 + ((model->moving && selected) ? MOVE_OFFSET : 0);
        const uint8_t row_y = 14 + i * FRAME_HEIGHT + (has_sep ? (idx >= ADD_ROW_IDX ? 2 : 0) : 1);

        if(has_sep && idx == ADD_ROW_IDX) {
            canvas_set_color(canvas, ColorBlack);
            for(uint8_t sx = 2; sx <= right_edge; sx += 2) {
                canvas_draw_dot(canvas, sx, row_y - 2);
            }
        }

        size_t scroll_counter = 0;
        if(selected) {
            main_menu_settings_draw_frame(
                canvas, row_y, scrollbar, model->moving, model->hold_progress);
            if(item->kind == MainMenuEntryExternal && model->scroll_counter >= SCROLL_DELAY) {
                scroll_counter = model->scroll_counter - SCROLL_DELAY;
            }
        } else {
            canvas_set_color(canvas, ColorBlack);
        }

        const uint8_t icon_y = row_y + 1;
        const uint8_t text_y = row_y + 9;

        if(item->kind == MainMenuEntryMenuStyle) {
            main_menu_settings_draw_style_icon(canvas, x, icon_y);
        } else if(item->kind == MainMenuEntryIconMode) {
            main_menu_settings_draw_scale_icon(canvas, x, icon_y);
        } else if(item->kind == MainMenuEntryAddExternal) {
            main_menu_settings_draw_plus_icon(canvas, x, icon_y);
        } else if(item->fap_icon) {
            canvas_draw_bitmap(canvas, x, icon_y, FAP_ICON_SIZE, FAP_ICON_SIZE, item->fap_icon);
        } else {
            canvas_draw_icon(canvas, x, icon_y, item->icon);
        }

        uint8_t label_x = x + 13;
        if(idx >= FIRST_APP_IDX) {
            char pos_str[16];
            snprintf(pos_str, sizeof(pos_str), "%zu. ", idx - FIRST_APP_IDX + 1);
            canvas_draw_str(canvas, label_x, text_y, pos_str);
            label_x += canvas_string_width(canvas, pos_str);
        }

        if(item->kind == MainMenuEntryExternal) {
            const uint8_t badge_w = 18;
            const uint8_t max_label_w =
                (right_edge > badge_w + label_x) ? (right_edge - badge_w - label_x) : 0;
            elements_scrollable_text_line_str(
                canvas, label_x, text_y, max_label_w, item->name, scroll_counter, !selected, false);
            canvas_draw_str_aligned(
                canvas, right_edge, text_y, AlignRight, AlignBottom, item->missing ? "N/A" : "EXT");
        } else {
            canvas_draw_str(canvas, label_x, text_y, item->name);
        }

        const char* value = NULL;
        if(item->kind == MainMenuEntryMenuStyle) {
            value = main_menu_settings_style_name(model);
        } else if(item->kind == MainMenuEntryIconMode) {
            value = main_menu_icon_mode_names[model->icon_mode];
        }

        if(value) {
            const uint8_t value_w = canvas_string_width(canvas, value);
            canvas_draw_icon(canvas, right_edge - 3, icon_y + 2, &I_ButtonRightSmall_3x5);
            canvas_draw_str_aligned(
                canvas, right_edge - 5, text_y, AlignRight, AlignBottom, value);
            canvas_draw_icon(
                canvas, right_edge - 10 - value_w, icon_y + 2, &I_ButtonLeftSmall_3x5);
        } else if(item->kind == MainMenuEntryAddExternal) {
            canvas_draw_icon(canvas, right_edge - 5, icon_y + 1, &I_ButtonRight_4x7);
        } else if(item->kind == MainMenuEntryBuiltin) {
            if(item->locked) {
                canvas_draw_icon(canvas, right_edge - 7, icon_y + 1, &I_Lock_7x8);
            } else {
                main_menu_settings_draw_checkbox(
                    canvas, right_edge - 7, icon_y + 1, !item->hidden);
            }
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

static void main_menu_settings_add_external(MainMenuSettingsApp* app) {
    bool full = false;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        { full = model->count - FIRST_APP_IDX >= LOADER_MENU_CONFIG_MAX_ITEMS; },
        false);
    if(full) {
        char text[80];
        snprintf(
            text,
            sizeof(text),
            "The menu holds %u items,\nhidden ones included.\nRemove an app first.",
            (unsigned)LOADER_MENU_CONFIG_MAX_ITEMS);
        main_menu_settings_show_message(app, "Menu Full", text);
        return;
    }

    FuriString* path = furi_string_alloc_set_str(EXT_PATH("apps"));
    DialogsFileBrowserOptions options;
    dialog_file_browser_set_basic_options(&options, ".fap", &I_unknown_10px);
    options.base_path = EXT_PATH("apps");
    options.item_loader_callback = main_menu_settings_fap_item_callback;
    options.item_loader_context = app;

    if(dialog_file_browser_show(app->dialogs, path, path, &options)) {
        bool pinned = false;
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                const size_t existing =
                    main_menu_settings_find_pinned(model, furi_string_get_cstr(path));
                if(existing < model->count) {
                    main_menu_settings_select(model, existing);
                    pinned = true;
                }
            },
            true);

        // Already in the menu, and now selected
        if(pinned) {
            furi_string_free(path);
            return;
        }

        MainMenuEntry entry;
        Storage* storage = furi_record_open(RECORD_STORAGE);
        main_menu_settings_make_pinned(app, storage, furi_string_get_cstr(path), "", NULL, &entry);
        furi_record_close(RECORD_STORAGE);

        if(entry.missing) {
            main_menu_entry_clear(&entry);
            main_menu_settings_show_message(
                app, "Cannot Add", "This app cannot be read.\nIt may be damaged.");
        } else {
            with_view_model(
                app->view,
                MainMenuSettingsModel * model,
                {
                    main_menu_settings_append(model);
                    memmove(
                        &model->items[FIRST_APP_IDX + 1],
                        &model->items[FIRST_APP_IDX],
                        (model->count - FIRST_APP_IDX - 1) * sizeof(MainMenuEntry));
                    model->items[FIRST_APP_IDX] = entry;
                    model->layout_changed = true;
                    main_menu_settings_select(model, FIRST_APP_IDX);
                },
                true);
        }
    }

    furi_string_free(path);
}

static void main_menu_settings_cancel_hold(MainMenuSettingsApp* app) {
    bool holding = false;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            holding = model->holding_ok;
            model->holding_ok = false;
            model->hold_progress = 0;
        },
        holding);
    if(holding) {
        furi_timer_stop(app->hold_timer);
    }
}

static void main_menu_settings_hold_timer_callback(void* context) {
    MainMenuSettingsApp* app = context;
    bool stop = false;
    bool completed = false;
    bool redraw = false;

    const uint32_t delay_ticks = furi_ms_to_ticks(HOLD_DELAY_MS);
    const uint32_t duration_ticks = furi_ms_to_ticks(HOLD_DURATION_MS);
    const uint32_t now = furi_get_tick();

    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            const uint32_t elapsed = now - model->hold_start_tick;
            if(!model->holding_ok) {
                stop = true;
            } else if(elapsed >= duration_ticks) {
                // Only pinned apps and built-ins that can be hidden start a hold
                MainMenuEntry* item = &model->items[model->item_idx];
                if(item->kind == MainMenuEntryExternal) {
                    main_menu_settings_remove_entry(model, model->item_idx);
                } else {
                    item->hidden = !item->hidden;
                }
                model->layout_changed = true;
                model->holding_ok = false;
                model->hold_progress = 0;
                stop = true;
                completed = true;
                redraw = true;
            } else if(elapsed >= delay_ticks) {
                const uint8_t progress =
                    MAX(1U, ((elapsed - delay_ticks) * 100U) / (duration_ticks - delay_ticks));
                redraw = progress != model->hold_progress;
                model->hold_progress = progress;
            }
        },
        redraw);

    if(stop) {
        furi_timer_stop(app->hold_timer);
    }
    if(completed) {
        notification_message(app->notifications, &sequence_single_vibro);
    }
}

static bool main_menu_settings_input_callback(InputEvent* event, void* context) {
    MainMenuSettingsApp* app = context;
    const bool step = event->type == InputTypeShort || event->type == InputTypeRepeat;
    bool consumed = true;
    bool start_hold = false;
    bool locked = false;
    bool add_external = false;

    if(event->key == InputKeyOk && event->type == InputTypePress) {
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                const MainMenuEntry* item = &model->items[model->item_idx];
                if(!model->moving && (item->kind == MainMenuEntryExternal ||
                                      (item->kind == MainMenuEntryBuiltin && !item->locked))) {
                    model->holding_ok = true;
                    model->hold_start_tick = furi_get_tick();
                    start_hold = true;
                }
            },
            false);
    } else if(event->key == InputKeyOk && event->type == InputTypeRelease) {
        main_menu_settings_cancel_hold(app);
    } else if(event->key == InputKeyOk && event->type == InputTypeShort) {
        // Short arrives before Release
        main_menu_settings_cancel_hold(app);
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                const MainMenuEntryKind kind = model->items[model->item_idx].kind;
                if(kind == MainMenuEntryAddExternal) {
                    add_external = true;
                } else if(kind == MainMenuEntryMenuStyle || kind == MainMenuEntryIconMode) {
                    main_menu_settings_step_value(model, true);
                } else if(model->moving) {
                    main_menu_settings_end_move(model);
                } else {
                    model->moving = true;
                    model->move_origin_idx = model->item_idx;
                }
                model->scroll_counter = 0;
            },
            true);
    } else if(event->key == InputKeyOk && event->type == InputTypeLong) {
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                if(model->moving) {
                    main_menu_settings_end_move(model);
                } else {
                    locked = model->items[model->item_idx].locked;
                }
            },
            true);
    } else if((event->key == InputKeyUp || event->key == InputKeyDown) && step) {
        main_menu_settings_cancel_hold(app);
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                // Wraps around the whole list, or around the apps while one is being moved
                const size_t first = model->moving ? FIRST_APP_IDX : 0;
                const size_t span = model->count - first;
                const size_t from = model->item_idx;
                const size_t to =
                    first + (from - first + (event->key == InputKeyUp ? span - 1 : 1)) % span;
                if(model->moving) main_menu_settings_move_entry(model, from, to);
                main_menu_settings_select(model, to);
            },
            true);
    } else if((event->key == InputKeyLeft || event->key == InputKeyRight) && step) {
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            { main_menu_settings_step_value(model, event->key == InputKeyRight); },
            true);
    } else if(
        event->key == InputKeyBack &&
        (event->type == InputTypeShort || event->type == InputTypeLong)) {
        main_menu_settings_cancel_hold(app);
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                consumed = model->moving;
                if(model->moving) {
                    main_menu_settings_move_entry(model, model->item_idx, model->move_origin_idx);
                    model->moving = false;
                    main_menu_settings_select(model, model->move_origin_idx);
                }
            },
            consumed);
    } else {
        consumed = false;
    }

    if(start_hold) {
        furi_timer_start(app->hold_timer, furi_ms_to_ticks(HOLD_TICK_MS));
    }
    if(locked) {
        notification_message(app->notifications, &sequence_error);
    }
    if(add_external) {
        view_dispatcher_send_custom_event(app->view_dispatcher, MainMenuSettingsEventAddExternal);
    }
    return consumed;
}

static bool main_menu_settings_custom_event_callback(void* context, uint32_t event) {
    MainMenuSettingsApp* app = context;
    if(event == MainMenuSettingsEventAddExternal) {
        main_menu_settings_add_external(app);
        return true;
    }
    return false;
}

static uint32_t main_menu_settings_previous_callback(void* context) {
    UNUSED(context);
    return VIEW_NONE;
}

static void main_menu_settings_scroll_timer_callback(void* context) {
    MainMenuSettingsApp* app = context;
    bool redraw = false;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            if(model->items[model->item_idx].kind == MainMenuEntryExternal) {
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
    app->compress = compress_alloc(CompressTypeHeatshrink, &compress_config_heatshrink_default);

    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(
        app->view_dispatcher, main_menu_settings_custom_event_callback);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    // Claim the screen before the SD reads below, a manifest per style and per pinned .fap: until
    // a view is current, the menu this was opened from shows through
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
        furi_timer_alloc(main_menu_settings_scroll_timer_callback, FuriTimerTypePeriodic, app);
    app->hold_timer =
        furi_timer_alloc(main_menu_settings_hold_timer_callback, FuriTimerTypePeriodic, app);

    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            main_menu_settings_styles_load(model);
            strlcpy(app->loaded_style, model->menu_style, sizeof(app->loaded_style));
            app->layout_read = main_menu_settings_load(app, model);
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
        },
        false);

    view_free(app->view);
    compress_free(app->compress);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_DIALOGS);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t main_menu_settings_app(void* p) {
    UNUSED(p);
    MainMenuSettingsApp* app = main_menu_settings_app_alloc();
    if(app->layout_read) {
        view_dispatcher_run(app->view_dispatcher);
        main_menu_settings_save(app);
    } else {
        // Editing a layout that could not be read would save over it
        main_menu_settings_show_message(
            app, "Cannot Read", "Cannot read the menu\nlayout from the SD card.");
    }
    main_menu_settings_app_free(app);
    return 0;
}
