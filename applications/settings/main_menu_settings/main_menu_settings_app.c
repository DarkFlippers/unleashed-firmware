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
#define ADD_ROW_IDX      4U // Layout, Style, Ext Icon, Reset, then Add
#define FIRST_APP_IDX    5U
#define SCROLL_INTERVAL  333 // MENU_SCROLL_INTERVAL_MS in gui/modules/menu.c, which is private
#define SCROLL_DELAY     2 // Extra steps a long name stays still before it moves
#define HOLD_DELAY_MS    180U // No progress bar for a short press
#define HOLD_DURATION_MS 680U
#define HOLD_TICK_MS     30U
#define BADGE_WIDTH      18U // The EXT or N/A badge right of a pinned app's name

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
    MainMenuEntryLayout,
    MainMenuEntryMenuStyle,
    MainMenuEntryIconMode,
    MainMenuEntryReset,
    MainMenuEntryAddExternal,
    MainMenuEntryBuiltin,
    MainMenuEntryExternal,
} MainMenuEntryKind;

typedef struct {
    FuriString* file;
    FuriString* name;
} MainMenuStyleEntry;

// The Style, Ext Icon and Add rows use only kind and name
typedef struct {
    MainMenuEntryKind kind;
    const char* name; // Builtin: static. External: owned_name
    char* owned_name;
    char* path;
    const Icon* icon; // Builtin, and External without fap_icon
    uint8_t* fap_icon; // External: the 10x10 manifest icon, after an uncompressed frame header
    uint8_t* cached_icon; // Missing External: the 14x14 icon the layout file cached, saved back
    bool folder; // External-shaped row, but points at a category instead of a FAP
    bool missing; // External that cannot be read, kept so that a save does not drop it
    bool hidden; // Builtin
    bool locked; // Builtin: Settings
} MainMenuEntry;

typedef struct {
    MainMenuEntry* items;
    size_t count;
    size_t item_idx;
    size_t list_offset;
    size_t move_origin_idx;
    size_t scroll_counter;
    bool name_scrolls; // The selected name is wider than its row, as of the last draw
    bool moving;
    bool holding_ok;
    uint32_t hold_start_tick;
    uint8_t hold_progress; // 0 whenever holding_ok is clear
    MainMenuIconMode icon_mode;
    bool layout_changed;
    bool categories;
    MainMenuStyleEntry* styles;
    size_t styles_count;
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
    LoaderMenuConfigRead layout_read; // What main() asks about before the list opens
    char loaded_style[MENU_STYLE_SIZE];
    bool switch_layout;
} MainMenuSettingsApp;

typedef struct {
    MainMenuSettingsApp* app;
    MainMenuSettingsModel* model;
    Storage* storage;
    uint8_t icon_mode; // Known before any pinned app: a save writes it first
} MainMenuSettingsLoad;

static void main_menu_entry_clear(MainMenuEntry* entry) {
    free(entry->owned_name);
    free(entry->path);
    free(entry->fap_icon);
    free(entry->cached_icon);
    memset(entry, 0, sizeof(MainMenuEntry));
}

static size_t main_menu_settings_capacity(void) {
    return FIRST_APP_IDX + loader_menu_config_slot_count() + LOADER_MENU_CONFIG_MAX_PINNED +
           LOADER_MENU_MAX_FOLDERS;
}

// Every built-in is listed, hidden ones too
static size_t main_menu_settings_pinned_count(const MainMenuSettingsModel* model) {
    size_t count = 0;
    for(size_t i = FIRST_APP_IDX; i < model->count; i++) {
        const MainMenuEntry* item = &model->items[i];
        if(item->kind == MainMenuEntryExternal && !item->folder) ++count;
    }
    return count;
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

static MainMenuIconMode main_menu_icon_mode_from_digit(uint8_t digit) {
    return digit < MainMenuIconModeCount ? digit : MainMenuIconModeZoom;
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
static uint8_t* main_menu_settings_decode_icon(Compress* compress, const uint8_t* raw) {
    uint8_t* icon = malloc(1 + FAP_ICON_BYTES);
    const size_t packed = raw[2] | (raw[3] << 8);
    size_t decoded = 0;
    bool ok = false;
    if(raw[0] == 0) {
        memcpy(&icon[1], &raw[1], FAP_ICON_BYTES);
        ok = true;
    } else if(raw[0] == 1 && packed <= FAP_MANIFEST_MAX_ICON_SIZE - 4) {
        // compress_decode takes the size from the header, not from data_in_size: keep it in raw
        ok = compress_decode(
                 compress, (uint8_t*)raw, 4 + packed, &icon[1], FAP_ICON_BYTES, &decoded) &&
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
static FlipperApplicationPreloadStatus
    main_menu_settings_read_fap(MainMenuSettingsApp* app, Storage* storage, MainMenuEntry* entry) {
    FlipperApplication* fap = flipper_application_alloc(storage, firmware_api_interface);
    FlipperApplicationPreloadStatus status =
        flipper_application_preload_manifest(fap, entry->path);
    if(status == FlipperApplicationPreloadStatusApiTooOld ||
       status == FlipperApplicationPreloadStatusApiTooNew) {
        status = FlipperApplicationPreloadStatusSuccess;
    }
    if(status == FlipperApplicationPreloadStatusSuccess) {
        const FlipperApplicationManifest* manifest = flipper_application_get_manifest(fap);
        char name[FAP_MANIFEST_MAX_APP_NAME_LENGTH + 1] = {0};
        memcpy(name, manifest->name, FAP_MANIFEST_MAX_APP_NAME_LENGTH);
        if(name[0]) entry->owned_name = strdup(name);
        if(manifest->has_icon) {
            entry->fap_icon =
                main_menu_settings_decode_icon(app->compress, (const uint8_t*)manifest->icon);
            if(!entry->fap_icon) FURI_LOG_W(TAG, "Icon of %s does not decode", entry->path);
        }
    } else {
        FURI_LOG_W(
            TAG,
            "Cannot read %s: %s",
            entry->path,
            flipper_application_preload_status_to_string(status));
    }
    flipper_application_free(fap);
    return status;
}

// A .fap that cannot be read keeps the name and icon the layout file cached for it
static FlipperApplicationPreloadStatus main_menu_settings_make_pinned(
    MainMenuSettingsApp* app,
    Storage* storage,
    const char* path,
    const char* cached_name,
    const uint8_t* cached_icon,
    MainMenuEntry* entry) {
    *entry = (MainMenuEntry){.kind = MainMenuEntryExternal, .path = strdup(path)};
    const FlipperApplicationPreloadStatus status =
        main_menu_settings_read_fap(app, storage, entry);
    if(status != FlipperApplicationPreloadStatusSuccess) {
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
    return status;
}

static bool main_menu_icon_pixel(const uint8_t* xbm, uint8_t x, uint8_t y) {
    return xbm[y * 2U + x / 8U] & (1U << (x % 8U));
}

// Whether pixel (x, y) of the 14x14 menu icon is set
static bool
    main_menu_icon_sample(const uint8_t* src, uint8_t x, uint8_t y, MainMenuIconMode mode) {
    const uint8_t size = LOADER_MENU_CONFIG_ICON_SIZE;
    if(mode == MainMenuIconModeZoom) {
        // The source pixel under the menu pixel's centre
        return main_menu_icon_pixel(
            src,
            (x * FAP_ICON_SIZE + FAP_ICON_SIZE / 2) / size,
            (y * FAP_ICON_SIZE + FAP_ICON_SIZE / 2) / size);
    }
    if(mode == MainMenuIconModeSmooth) {
        // On a grid of 1/140ths a source pixel spans 14 units and a menu pixel 10
        const uint8_t x0 = x * FAP_ICON_SIZE;
        const uint8_t y0 = y * FAP_ICON_SIZE;
        uint8_t area = 0;
        for(uint8_t sy = y0 / size; sy <= (y0 + FAP_ICON_SIZE - 1) / size; sy++) {
            const uint8_t h = MIN(y0 + FAP_ICON_SIZE, (sy + 1U) * size) - MAX(y0, sy * size);
            for(uint8_t sx = x0 / size; sx <= (x0 + FAP_ICON_SIZE - 1) / size; sx++) {
                if(main_menu_icon_pixel(src, sx, sy)) {
                    area += h * (MIN(x0 + FAP_ICON_SIZE, (sx + 1U) * size) - MAX(x0, sx * size));
                }
            }
        }
        return area >= FAP_ICON_SIZE * FAP_ICON_SIZE / 2;
    }
    // Unscaled and centred: left of or above the icon the uint8_t wraps, so the upper bound alone
    // rejects both sides of each axis
    const uint8_t sx = x - (size - FAP_ICON_SIZE) / 2;
    const uint8_t sy = y - (size - FAP_ICON_SIZE) / 2;
    if(sx < FAP_ICON_SIZE && sy < FAP_ICON_SIZE) return main_menu_icon_pixel(src, sx, sy);
    // The outer ring, with the corners left clear so that the frame looks rounded
    return mode == MainMenuIconModeFrame && ((x % (size - 1) == 0) != (y % (size - 1) == 0));
}

// Renders here, so that the main menu reads a finished 14x14 icon and never parses an ELF
static void
    main_menu_settings_render_icon(const uint8_t* src, uint8_t* dst, MainMenuIconMode mode) {
    memset(dst, 0, LOADER_MENU_CONFIG_ICON_BYTES);
    for(uint8_t y = 0; y < LOADER_MENU_CONFIG_ICON_SIZE; y++) {
        for(uint8_t x = 0; x < LOADER_MENU_CONFIG_ICON_SIZE; x++) {
            if(main_menu_icon_sample(src, x, y, mode)) dst[y * 2U + x / 8U] |= 1U << (x % 8U);
        }
    }
}

// Whether the name or rendered icon the layout file cached for the main menu no longer matches
static bool main_menu_settings_cache_stale(
    const MainMenuEntry* entry,
    const LoaderMenuConfigItem* item,
    MainMenuIconMode mode) {
    if(strcmp(entry->name, item->name) != 0) return true;
    if(!entry->fap_icon || !item->icon) return !entry->fap_icon != !item->icon;
    uint8_t rendered[LOADER_MENU_CONFIG_ICON_BYTES];
    main_menu_settings_render_icon(&entry->fap_icon[1], rendered, mode);
    return memcmp(rendered, item->icon, sizeof(rendered)) != 0;
}

// Menu 2.0 data lives in this SD app, not in the firmware image.
static const char* const main_menu_categories[] = {
    "Bluetooth",
    "Games",
    "GPIO",
    "iButton",
    "Infrared",
    "Media",
    "NFC",
    "RFID",
    "Scripts",
    "Sub-GHz",
    "Tools",
    "USB",
};
static_assert(COUNT_OF(main_menu_categories) == LOADER_MENU_MAX_FOLDERS, "Menu 2.0 preset");

static void main_menu_settings_set_folder(
    MainMenuEntry* entry,
    const char* path,
    const char* label,
    const uint8_t* icon) {
    *entry = (MainMenuEntry){
        .kind = MainMenuEntryExternal,
        .folder = true,
        .path = strdup(path),
        .owned_name = strdup(label[0] ? label : path + LOADER_MENU_APPS_PREFIX_LEN),
    };
    entry->name = entry->owned_name;
    entry->icon = main_menu_settings_icon_for_name(entry->name);
    if(icon) {
        entry->cached_icon = malloc(LOADER_MENU_CONFIG_ICON_BYTES);
        memcpy(entry->cached_icon, icon, LOADER_MENU_CONFIG_ICON_BYTES);
    }
}

static bool main_menu_settings_profile_hidden(const char* name) {
    return strcmp(name, LOADER_APPLICATIONS_NAME) != 0 &&
           strcmp(name, LOADER_MENU_CONFIG_SETTINGS_NAME) != 0;
}

static void main_menu_settings_seed_profile(FuriString* layout) {
    loader_menu_config_begin(layout, MainMenuIconModeZoom);
    FuriString* path = furi_string_alloc();
    for(size_t i = 0; i < COUNT_OF(main_menu_categories); i++) {
        const char* name = main_menu_categories[i];
        furi_string_printf(path, LOADER_MENU_APPS_PREFIX "%s", name);
        loader_menu_config_add_pinned(layout, furi_string_get_cstr(path), NULL, name, true);
    }
    loader_menu_config_add_builtin(layout, LOADER_APPLICATIONS_NAME, false);
    const size_t slots = loader_menu_config_slot_count();
    for(size_t i = 0; i < slots; i++) {
        const Icon* unused;
        const char* name = loader_menu_config_slot(i, &unused);
        if(main_menu_settings_profile_hidden(name))
            loader_menu_config_add_builtin(layout, name, true);
    }
    loader_menu_config_add_builtin(layout, LOADER_MENU_CONFIG_SETTINGS_NAME, false);
    loader_menu_config_finish(layout);
    furi_string_free(path);
}

static void main_menu_settings_add_config_item(const LoaderMenuConfigItem* item, void* context) {
    MainMenuSettingsLoad* load = context;
    MainMenuEntry* entry = main_menu_settings_append(load->model);
    if(item->folder) {
        main_menu_settings_set_folder(entry, item->path, item->name, item->icon);
    } else if(item->path) {
        main_menu_settings_make_pinned(
            load->app, load->storage, item->path, item->name, item->icon, entry);
        // An app updated with a new name or icon: the save on the way out refreshes the cache
        if(!entry->missing && main_menu_settings_cache_stale(
                                  entry, item, main_menu_icon_mode_from_digit(load->icon_mode))) {
            load->model->layout_changed = true;
        }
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

static LoaderMenuConfigRead
    main_menu_settings_load(MainMenuSettingsApp* app, MainMenuSettingsModel* model) {
    model->items = malloc(main_menu_settings_capacity() * sizeof(MainMenuEntry));
    model->items[model->count++] = (MainMenuEntry){
        .kind = MainMenuEntryLayout,
        .name = "Layout",
        .icon = &I_Apps_10px,
    };
    model->items[model->count++] =
        (MainMenuEntry){.kind = MainMenuEntryMenuStyle, .name = "Style"};
    model->items[model->count++] =
        (MainMenuEntry){.kind = MainMenuEntryIconMode, .name = "Ext Icon"};
    model->items[model->count++] = (MainMenuEntry){
        .kind = MainMenuEntryReset,
        .name = "Reset to default",
        .icon = &I_back_10px,
    };
    model->items[model->count++] =
        (MainMenuEntry){.kind = MainMenuEntryAddExternal, .name = "Add external app"};

    Storage* storage = furi_record_open(RECORD_STORAGE);
    MainMenuSettingsLoad load = {.app = app, .model = model, .storage = storage};
    const LoaderMenuConfigRead read = loader_menu_config_load(
        storage, main_menu_settings_add_config_item, &load, &load.icon_mode, &model->categories);
    furi_record_close(RECORD_STORAGE);

    model->icon_mode = main_menu_icon_mode_from_digit(load.icon_mode);
    if(read != LoaderMenuConfigReadOk) {
        FURI_LOG_W(
            TAG,
            "Layout file not whole, read %s",
            read == LoaderMenuConfigReadCopy    ? "the spare copy" :
            read == LoaderMenuConfigReadPartial ? "part of it" :
                                                  "none of it");
        // If main() opens the list, the save on the way out writes a whole one
        model->layout_changed = true;
    }
    return read;
}

static void
    main_menu_settings_write_layout(const MainMenuSettingsModel* model, FuriString* layout) {
    loader_menu_config_begin(layout, model->icon_mode);
    uint8_t rendered[LOADER_MENU_CONFIG_ICON_BYTES];
    for(size_t i = FIRST_APP_IDX; i < model->count; i++) {
        const MainMenuEntry* item = &model->items[i];
        if(item->kind == MainMenuEntryBuiltin) {
            loader_menu_config_add_builtin(layout, item->name, item->hidden);
            continue;
        }
        const uint8_t* icon = item->cached_icon;
        if(item->fap_icon) {
            main_menu_settings_render_icon(&item->fap_icon[1], rendered, model->icon_mode);
            icon = rendered;
        }
        loader_menu_config_add_pinned(layout, item->path, icon, item->name, item->folder);
    }
    loader_menu_config_finish(layout);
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

static DialogMessageButton main_menu_settings_dialog(
    MainMenuSettingsApp* app,
    const char* header,
    const char* text,
    const char* left,
    const char* center,
    const char* right) {
    notification_message(app->notifications, &sequence_error);
    DialogMessage* message = dialog_message_alloc();
    dialog_message_set_header(message, header, 64, 0, AlignCenter, AlignTop);
    dialog_message_set_text(message, text, 64, 30, AlignCenter, AlignCenter);
    dialog_message_set_buttons(message, left, center, right);
    const DialogMessageButton button = dialog_message_show(app->dialogs, message);
    dialog_message_free(message);
    return button;
}

static bool main_menu_settings_whole(Storage* storage, const char* path) {
    Stream* stream = buffered_file_stream_alloc(storage);
    const bool whole = loader_menu_config_open(stream, path);
    buffered_file_stream_close(stream);
    stream_free(stream);
    return whole;
}

// A rename never replaces the other layout. Handle an interrupted category save by
// promoting its whole spare, leaving the Default profile untouched in every case.
static bool main_menu_settings_switch_profile(Storage* storage, bool was_enabled) {
    if(was_enabled) {
        return !storage_file_exists(storage, LOADER_MENU_CATEGORIES_OFF) &&
               storage_common_rename(
                   storage, LOADER_MENU_CATEGORIES_PATH, LOADER_MENU_CATEGORIES_OFF) == FSE_OK;
    }
    if(main_menu_settings_whole(storage, LOADER_MENU_CATEGORIES_TEMP)) {
        return storage_common_rename(
                   storage, LOADER_MENU_CATEGORIES_TEMP, LOADER_MENU_CATEGORIES_PATH) == FSE_OK;
    }
    // Never silently overwrite damaged settings.
    if(storage_file_exists(storage, LOADER_MENU_CATEGORIES_PATH)) return false;
    if(storage_file_exists(storage, LOADER_MENU_CATEGORIES_OFF)) {
        return main_menu_settings_whole(storage, LOADER_MENU_CATEGORIES_OFF) &&
               storage_common_rename(
                   storage, LOADER_MENU_CATEGORIES_OFF, LOADER_MENU_CATEGORIES_PATH) == FSE_OK;
    }
    FuriString* layout = furi_string_alloc();
    main_menu_settings_seed_profile(layout);
    const bool saved = loader_menu_config_save(storage, layout, true);
    furi_string_free(layout);
    return saved;
}

// Once, on the way out: the menu reads the layout only when it is shown again
static void main_menu_settings_save(MainMenuSettingsApp* app) {
    FuriString* layout = NULL;
    char style[MENU_STYLE_SIZE];
    bool categories;
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            if(model->layout_changed) {
                layout = furi_string_alloc();
                main_menu_settings_write_layout(model, layout);
            }
            strlcpy(style, model->menu_style, sizeof(style));
            categories = model->categories;
        },
        false);

    if(strcmp(style, app->loaded_style) != 0) {
        main_menu_settings_save_style(style);
    }
    bool saved = true;
    if(layout) {
        Storage* storage = furi_record_open(RECORD_STORAGE);
        // Not "Discard": a save that failed part way may already show in the menu. Back retries
        while(!(saved = loader_menu_config_save(storage, layout, categories)) &&
              main_menu_settings_dialog(
                  app,
                  "Save Failed",
                  "Cannot write the menu\nlayout to the SD card.",
                  "Exit",
                  NULL,
                  "Retry") != DialogMessageButtonLeft) {
        }
        furi_record_close(RECORD_STORAGE);
        furi_string_free(layout);
    }
    if(app->switch_layout && saved) {
        Storage* storage = furi_record_open(RECORD_STORAGE);
        const bool switched = main_menu_settings_switch_profile(storage, categories);
        furi_record_close(RECORD_STORAGE);
        if(!switched) {
            main_menu_settings_dialog(
                app,
                "Layout Not Changed",
                "Check the SD card or\nrecover the layout file.",
                NULL,
                "OK",
                NULL);
        }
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
}

// 0 for Default or a style not in the list, else its place in styles plus one
static size_t main_menu_settings_style_idx(const MainMenuSettingsModel* model) {
    for(size_t i = 0; i < model->styles_count; i++) {
        if(furi_string_equal_str(model->styles[i].file, model->menu_style)) return i + 1;
    }
    return 0;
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
    main_menu_settings_move_entry(model, idx, model->count - 1);
    model->count--;
    main_menu_settings_select(model, MIN(model->item_idx, model->count - 1));
}

static void main_menu_settings_reset_default(MainMenuSettingsModel* model) {
    for(size_t i = FIRST_APP_IDX; i < model->count; i++) {
        main_menu_entry_clear(&model->items[i]);
    }
    model->count = FIRST_APP_IDX;

    if(model->categories) {
        FuriString* path = furi_string_alloc();
        for(size_t i = 0; i < COUNT_OF(main_menu_categories); i++) {
            const char* name = main_menu_categories[i];
            furi_string_printf(path, LOADER_MENU_APPS_PREFIX "%s", name);
            main_menu_settings_set_folder(
                main_menu_settings_append(model), furi_string_get_cstr(path), name, NULL);
        }
        furi_string_free(path);
    }
    const size_t slots = loader_menu_config_slot_count();
    for(size_t slot = 0; slot < slots; slot++) {
        const Icon* app_icon;
        const char* name = loader_menu_config_slot(slot, &app_icon);
        *main_menu_settings_append(model) = (MainMenuEntry){
            .kind = MainMenuEntryBuiltin,
            .name = name,
            .icon = main_menu_settings_icon_for_name(name),
            .hidden = model->categories && main_menu_settings_profile_hidden(name),
            .locked = (slot == slots - 1),
        };
    }
    model->menu_style[0] = '\0';
    model->icon_mode = MainMenuIconModeZoom;
    model->layout_changed = true;
    model->list_offset = 0;
    model->scroll_counter = 0;
}

static void main_menu_settings_end_move(MainMenuSettingsModel* model) {
    model->moving = false;
    if(model->item_idx != model->move_origin_idx) model->layout_changed = true;
}

// Steps the Style or Ext Icon value
static void main_menu_settings_step_value(MainMenuSettingsModel* model, bool forward) {
    const MainMenuEntryKind kind = model->items[model->item_idx].kind;
    if(kind == MainMenuEntryMenuStyle) {
        // After a failed scan the configured style may be unlisted, and stepping would drop it
        if(!model->styles_loaded) return;
        const size_t total = model->styles_count + 1; // Plus Default
        const size_t idx =
            (main_menu_settings_style_idx(model) + (forward ? 1 : total - 1)) % total;
        strlcpy(
            model->menu_style,
            idx ? furi_string_get_cstr(model->styles[idx - 1].file) : "",
            sizeof(model->menu_style));
    } else if(kind == MainMenuEntryIconMode) {
        model->icon_mode =
            (model->icon_mode + (forward ? 1 : MainMenuIconModeCount - 1)) % MainMenuIconModeCount;
        model->layout_changed = true;
    }
}

static const char* main_menu_settings_style_name(const MainMenuSettingsModel* model) {
    const size_t idx = main_menu_settings_style_idx(model);
    if(idx) return furi_string_get_cstr(model->styles[idx - 1].name);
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
        if(selected->kind == MainMenuEntryLayout) {
            hint = "OK:Switch";
        } else if(selected->kind == MainMenuEntryReset) {
            hint = "Hold:Reset";
        } else if(selected->kind == MainMenuEntryAddExternal) {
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
        canvas_draw_box(canvas, x + 2, y + 2, 3, 3);
    }
}

// A value between Left and Right arrows, at the right of the row
static void main_menu_settings_draw_value(
    Canvas* canvas,
    uint8_t right_edge,
    uint8_t icon_y,
    uint8_t text_y,
    const char* value) {
    const uint8_t value_w = canvas_string_width(canvas, value);
    canvas_draw_icon(canvas, right_edge - 3, icon_y + 2, &I_ButtonRightSmall_3x5);
    canvas_draw_str_aligned(canvas, right_edge - 5, text_y, AlignRight, AlignBottom, value);
    canvas_draw_icon(canvas, right_edge - 10 - value_w, icon_y + 2, &I_ButtonLeftSmall_3x5);
}

static void main_menu_settings_draw_row(
    Canvas* canvas,
    MainMenuSettingsModel* model,
    size_t idx,
    uint8_t row_y,
    bool scrollbar) {
    const MainMenuEntry* item = &model->items[idx];
    const bool selected = (idx == model->item_idx);
    const uint8_t right_edge = scrollbar ? 120 : 125;
    const uint8_t x = 2 + ((model->moving && selected) ? MOVE_OFFSET : 0);
    const uint8_t icon_y = row_y + 1;
    const uint8_t text_y = row_y + 9;

    if(selected) {
        main_menu_settings_draw_frame(
            canvas, row_y, scrollbar, model->moving, model->hold_progress);
    } else {
        canvas_set_color(canvas, ColorBlack);
    }

    if(item->kind == MainMenuEntryMenuStyle) {
        main_menu_settings_draw_style_icon(canvas, x, icon_y);
    } else if(item->kind == MainMenuEntryIconMode) {
        main_menu_settings_draw_scale_icon(canvas, x, icon_y);
    } else if(item->kind == MainMenuEntryAddExternal) {
        main_menu_settings_draw_plus_icon(canvas, x, icon_y);
    } else if(item->fap_icon) {
        canvas_draw_bitmap(canvas, x, icon_y, FAP_ICON_SIZE, FAP_ICON_SIZE, item->fap_icon);
    } else if(item->icon) {
        // canvas_draw_icon rejects NULL; a settings row may have no icon.
        canvas_draw_icon(canvas, x, icon_y, item->icon);
    }

    uint8_t label_x = x + 13;
    if(idx >= FIRST_APP_IDX) {
        char pos_str[16];
        snprintf(pos_str, sizeof(pos_str), "%zu. ", idx - FIRST_APP_IDX + 1);
        canvas_draw_str(canvas, label_x, text_y, pos_str);
        label_x += canvas_string_width(canvas, pos_str);
    }

    switch(item->kind) {
    case MainMenuEntryExternal: {
        const uint8_t label_w =
            (right_edge > BADGE_WIDTH + label_x) ? (right_edge - BADGE_WIDTH - label_x) : 0;
        size_t scroll = 0;
        if(selected) {
            model->name_scrolls = canvas_string_width(canvas, item->name) > label_w;
            if(model->scroll_counter >= SCROLL_DELAY)
                scroll = model->scroll_counter - SCROLL_DELAY;
        }
        elements_scrollable_text_line_str(
            canvas, label_x, text_y, label_w, item->name, scroll, !selected, false);
        canvas_draw_str_aligned(
            canvas,
            right_edge,
            text_y,
            AlignRight,
            AlignBottom,
            item->folder  ? "DIR" :
            item->missing ? "N/A" :
                            "EXT");
    } break;
    case MainMenuEntryBuiltin:
        canvas_draw_str(canvas, label_x, text_y, item->name);
        if(item->locked) {
            canvas_draw_icon(canvas, right_edge - 7, icon_y + 1, &I_Lock_7x8);
        } else {
            main_menu_settings_draw_checkbox(canvas, right_edge - 7, icon_y + 1, !item->hidden);
        }
        break;
    case MainMenuEntryReset:
        canvas_draw_str(canvas, label_x, text_y, item->name);
        break;
    case MainMenuEntryAddExternal:
        canvas_draw_str(canvas, label_x, text_y, item->name);
        canvas_draw_icon(canvas, right_edge - 5, icon_y + 1, &I_ButtonRight_4x7);
        break;
    case MainMenuEntryLayout:
        canvas_draw_str(canvas, label_x, text_y, item->name);
        canvas_draw_str_aligned(
            canvas,
            right_edge,
            text_y,
            AlignRight,
            AlignBottom,
            model->categories ? "Menu 2.0" : "Default");
        break;
    case MainMenuEntryMenuStyle:
        canvas_draw_str(canvas, label_x, text_y, item->name);
        main_menu_settings_draw_value(
            canvas, right_edge, icon_y, text_y, main_menu_settings_style_name(model));
        break;
    case MainMenuEntryIconMode:
        canvas_draw_str(canvas, label_x, text_y, item->name);
        main_menu_settings_draw_value(
            canvas, right_edge, icon_y, text_y, main_menu_icon_mode_names[model->icon_mode]);
        break;
    }
}

static void main_menu_settings_draw_callback(Canvas* canvas, void* _model) {
    MainMenuSettingsModel* model = _model;
    canvas_clear(canvas);

    main_menu_settings_draw_header(canvas, model);

    const bool scrollbar = model->count > VISIBLE_ITEMS;
    // A dotted line parts the Style and Ext Icon rows from the rest while it is on screen
    const bool has_sep = model->list_offset < ADD_ROW_IDX;

    model->name_scrolls = false;
    for(size_t i = 0; i < VISIBLE_ITEMS && model->list_offset + i < model->count; i++) {
        const size_t idx = model->list_offset + i;
        const uint8_t row_y = 14 + i * FRAME_HEIGHT + (has_sep ? (idx >= ADD_ROW_IDX ? 2 : 0) : 1);
        if(has_sep && idx == ADD_ROW_IDX) {
            canvas_set_color(canvas, ColorBlack);
            for(uint8_t sx = 2; sx <= (scrollbar ? 120 : 125); sx += 2) {
                canvas_draw_dot(canvas, sx, row_y - 2);
            }
        }
        main_menu_settings_draw_row(canvas, model, idx, row_y, scrollbar);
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
        { full = main_menu_settings_pinned_count(model) >= LOADER_MENU_CONFIG_MAX_PINNED; },
        false);
    if(full) {
        char text[64];
        snprintf(
            text,
            sizeof(text),
            "The menu holds %u added\napps. Remove one first.",
            (unsigned)LOADER_MENU_CONFIG_MAX_PINNED);
        main_menu_settings_dialog(app, "Menu Full", text, NULL, "OK", NULL);
        return;
    }

    FuriString* path = furi_string_alloc_set_str(EXT_PATH("apps"));
    DialogsFileBrowserOptions options;
    dialog_file_browser_set_basic_options(&options, ".fap", &I_unknown_10px);
    options.base_path = EXT_PATH("apps");
    options.item_loader_callback = main_menu_settings_fap_item_callback;
    options.item_loader_context = app;

    bool add = false;
    if(dialog_file_browser_show(app->dialogs, path, path, &options)) {
        with_view_model(
            app->view,
            MainMenuSettingsModel * model,
            {
                const size_t existing =
                    main_menu_settings_find_pinned(model, furi_string_get_cstr(path));
                add = existing == model->count;
                // Already in the menu: select it
                if(!add) main_menu_settings_select(model, existing);
            },
            true);
    }
    if(!add) {
        furi_string_free(path);
        return;
    }

    MainMenuEntry entry;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const FlipperApplicationPreloadStatus status =
        main_menu_settings_make_pinned(app, storage, furi_string_get_cstr(path), "", NULL, &entry);
    furi_record_close(RECORD_STORAGE);
    furi_string_free(path);

    if(status != FlipperApplicationPreloadStatusSuccess) {
        main_menu_entry_clear(&entry);
        char text[64];
        snprintf(
            text,
            sizeof(text),
            "This app cannot be read:\n%s",
            flipper_application_preload_status_to_string(status));
        main_menu_settings_dialog(app, "Cannot Add", text, NULL, "OK", NULL);
        return;
    }
    with_view_model(
        app->view,
        MainMenuSettingsModel * model,
        {
            *main_menu_settings_append(model) = entry;
            main_menu_settings_move_entry(model, model->count - 1, FIRST_APP_IDX);
            model->layout_changed = true;
            main_menu_settings_select(model, FIRST_APP_IDX);
        },
        true);
}

// The hold timer stops itself on its next tick
static void main_menu_settings_clear_hold(MainMenuSettingsModel* model) {
    model->holding_ok = false;
    model->hold_progress = 0;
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
                MainMenuEntry* item = &model->items[model->item_idx];
                if(item->kind == MainMenuEntryReset) {
                    main_menu_settings_reset_default(model);
                } else if(item->kind == MainMenuEntryExternal) {
                    main_menu_settings_remove_entry(model, model->item_idx);
                } else if(item->kind == MainMenuEntryBuiltin && !item->locked) {
                    item->hidden = !item->hidden;
                }
                model->layout_changed = true;
                main_menu_settings_clear_hold(model);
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
    const bool ok = event->key == InputKeyOk;
    const bool step = event->type == InputTypeShort || event->type == InputTypeRepeat;
    bool consumed = true;
    bool redraw = true;
    bool start_hold = false;
    bool locked = false;
    bool add_external = false;
    bool switch_layout = false;

    MainMenuSettingsModel* model = view_get_model(app->view);
    const MainMenuEntry* item = &model->items[model->item_idx];
    if(ok && event->type == InputTypePress) {
        redraw = false;
        if(!model->moving &&
           (item->kind == MainMenuEntryReset || item->kind == MainMenuEntryExternal ||
            (item->kind == MainMenuEntryBuiltin && !item->locked))) {
            model->holding_ok = true;
            model->hold_start_tick = furi_get_tick();
            start_hold = true;
        }
    } else if(ok && event->type == InputTypeRelease) {
        main_menu_settings_clear_hold(model);
    } else if(ok && event->type == InputTypeShort) {
        // Short arrives before Release
        main_menu_settings_clear_hold(model);
        if(item->kind == MainMenuEntryReset) {
            // Reset requires holding OK
        } else if(item->kind == MainMenuEntryLayout) {
            switch_layout = true;
        } else if(item->kind == MainMenuEntryAddExternal) {
            add_external = true;
        } else if(item->kind == MainMenuEntryMenuStyle || item->kind == MainMenuEntryIconMode) {
            main_menu_settings_step_value(model, true);
        } else if(model->moving) {
            main_menu_settings_end_move(model);
        } else {
            model->moving = true;
            model->move_origin_idx = model->item_idx;
        }
        model->scroll_counter = 0;
    } else if(ok && event->type == InputTypeLong) {
        if(model->moving) {
            main_menu_settings_end_move(model);
        } else {
            locked = item->locked;
        }
    } else if((event->key == InputKeyUp || event->key == InputKeyDown) && step) {
        main_menu_settings_clear_hold(model);
        // Wraps around the whole list, or around the apps while one is being moved
        const size_t first = model->moving ? FIRST_APP_IDX : 0;
        const size_t span = model->count - first;
        const size_t from = model->item_idx;
        const size_t to =
            first + (from - first + (event->key == InputKeyUp ? span - 1 : 1)) % span;
        if(model->moving) main_menu_settings_move_entry(model, from, to);
        main_menu_settings_select(model, to);
    } else if((event->key == InputKeyLeft || event->key == InputKeyRight) && step) {
        main_menu_settings_step_value(model, event->key == InputKeyRight);
    } else if(
        event->key == InputKeyBack &&
        (event->type == InputTypeShort || event->type == InputTypeLong)) {
        main_menu_settings_clear_hold(model);
        // Back cancels a move, else it leaves
        consumed = model->moving;
        redraw = consumed;
        if(model->moving) {
            main_menu_settings_move_entry(model, model->item_idx, model->move_origin_idx);
            model->moving = false;
            main_menu_settings_select(model, model->move_origin_idx);
        }
    } else {
        consumed = false;
        redraw = false;
    }
    view_commit_model(app->view, redraw);

    if(start_hold) {
        furi_timer_start(app->hold_timer, furi_ms_to_ticks(HOLD_TICK_MS));
    }
    if(locked) {
        notification_message(app->notifications, &sequence_error);
    }
    if(add_external) {
        main_menu_settings_add_external(app);
    }
    if(switch_layout) {
        app->switch_layout = true;
        view_dispatcher_stop(app->view_dispatcher);
    }
    return consumed;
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
            if(model->name_scrolls) {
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
    app->switch_layout = false;
    app->gui = furi_record_open(RECORD_GUI);
    app->dialogs = furi_record_open(RECORD_DIALOGS);
    app->notifications = furi_record_open(RECORD_NOTIFICATION);
    app->compress = compress_alloc(CompressTypeHeatshrink, &compress_config_heatshrink_default);

    app->view_dispatcher = view_dispatcher_alloc();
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
    bool edit = true;
    if(app->layout_read == LoaderMenuConfigReadPartial) {
        edit = main_menu_settings_dialog(
                   app,
                   "Layout Damaged",
                   "Some of it cannot\nbe read. Edit the\nrest and save it?",
                   "Exit",
                   NULL,
                   "Edit") == DialogMessageButtonRight;
    } else if(app->layout_read == LoaderMenuConfigReadFailed) {
        // Nothing of the file is shown, so only an explicit Reset may overwrite it
        edit = main_menu_settings_dialog(
                   app,
                   "Cannot Read",
                   "The menu layout cannot\nbe read. Start over\nfrom the default?",
                   "Exit",
                   NULL,
                   "Reset") == DialogMessageButtonRight;
    }
    if(edit) {
        view_dispatcher_run(app->view_dispatcher);
        main_menu_settings_save(app);
    }
    main_menu_settings_app_free(app);
    return 0;
}
