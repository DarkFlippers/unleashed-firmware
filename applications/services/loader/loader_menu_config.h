/**
 * @file loader_menu_config.h
 * @brief Main menu layout file, read by the loader menu and the Main Menu settings app
 *
 * Header-only, so the settings .fap compiles the same reader without a firmware export. One entry
 * per line, in menu order:
 * - `!icon=<digit>`: how the settings app renders pinned icons; the loader ignores it
 * - `+<name>` / `-<name>`: a built-in item, shown / hidden
 * - `@<path>|<icon>|<name>`: a pinned .fap with the name and 14x14 menu icon (hex XBM, may be
 *   empty) the settings app cached, so that building the menu never parses an ELF
 *
 * Built-ins the file does not list are added before Settings when Settings is last, else at the
 * end, so an app a firmware update adds does not land below Settings.
 */
#pragma once

#include <applications.h>
#include <storage/storage.h>
#include <toolbox/hex.h>
#include <toolbox/stream/buffered_file_stream.h>
#include "loader.h"

#define LOADER_MENU_CONFIG_PATH      INT_PATH(".main_menu.settings")
/** Written first and renamed over the real file; read if a save died before the rename */
#define LOADER_MENU_CONFIG_TEMP_PATH INT_PATH(".main_menu.settings.tmp")

/** Opens the settings list; it can be moved but not hidden, or the layout could never be undone */
#define LOADER_MENU_CONFIG_SETTINGS_NAME "Settings"

/** Most entries the menu holds: every built-in, hidden ones included, plus pinned .faps */
#define LOADER_MENU_CONFIG_MAX_ITEMS (40U)

/** Pinned .fap icon as cached in the file: 14x14 XBM, 2 bytes a row */
#define LOADER_MENU_CONFIG_ICON_SIZE  (14U)
#define LOADER_MENU_CONFIG_ICON_BYTES (LOADER_MENU_CONFIG_ICON_SIZE * 2U)

/** One menu entry, valid only during the callback */
typedef struct {
    size_t slot; /**< Built-in: index for loader_menu_config_slot_name() */
    const char* path; /**< Pinned .fap path, NULL for a built-in */
    const char* name; /**< Built-in: its name. Pinned: the cached name, may be empty */
    const uint8_t* icon; /**< Pinned: the cached icon, NULL if there is none */
    bool hidden; /**< Built-in the user hid */
    bool locked; /**< Settings: never hidden */
} LoaderMenuConfigItem;

typedef void (*LoaderMenuConfigCallback)(const LoaderMenuConfigItem* item, void* context);

/** Built-in slots: Apps, the internal apps, the menu .faps and Settings, in default order */
static inline size_t loader_menu_config_slot_count(void) {
    return 1 + FLIPPER_APPS_COUNT + FLIPPER_EXTERNAL_APPS_COUNT + 1;
}

static inline const char* loader_menu_config_slot_name(size_t slot) {
    if(slot == 0) return LOADER_APPLICATIONS_NAME;
    slot--;
    if(slot < FLIPPER_APPS_COUNT) return FLIPPER_APPS[slot].name;
    slot -= FLIPPER_APPS_COUNT;
    if(slot < FLIPPER_EXTERNAL_APPS_COUNT) return FLIPPER_EXTERNAL_APPS[slot].name;
    return LOADER_MENU_CONFIG_SETTINGS_NAME;
}

typedef struct {
    LoaderMenuConfigCallback callback;
    void* context;
    size_t slots;
    size_t pinned;
    bool* seen;
    bool settings_held; // Settings was read and held back, see loader_menu_config_load()
} LoaderMenuConfigReader;

static inline void
    loader_menu_config_emit_slot(LoaderMenuConfigReader* reader, size_t slot, bool hidden) {
    const bool locked = (slot == reader->slots - 1);
    const LoaderMenuConfigItem item = {
        .slot = slot,
        .name = loader_menu_config_slot_name(slot),
        .hidden = hidden && !locked,
        .locked = locked,
    };
    reader->callback(&item, reader->context);
}

static inline void loader_menu_config_release_settings(LoaderMenuConfigReader* reader) {
    if(reader->settings_held) {
        reader->settings_held = false;
        loader_menu_config_emit_slot(reader, reader->slots - 1, false);
    }
}

static inline void
    loader_menu_config_read_builtin(LoaderMenuConfigReader* reader, const char* line) {
    for(size_t slot = 0; slot < reader->slots; slot++) {
        if(reader->seen[slot] || strcmp(loader_menu_config_slot_name(slot), line + 1) != 0) {
            continue;
        }
        reader->seen[slot] = true;
        loader_menu_config_release_settings(reader);
        if(slot == reader->slots - 1) {
            reader->settings_held = true;
        } else {
            loader_menu_config_emit_slot(reader, slot, line[0] == '-');
        }
        return;
    }
}

static inline void loader_menu_config_read_pinned(
    LoaderMenuConfigReader* reader,
    const char* line,
    FuriString* path) {
    if(reader->slots + reader->pinned >= LOADER_MENU_CONFIG_MAX_ITEMS) return;

    const char* icon_hex = strchr(line, '|');
    const char* name = icon_hex ? strchr(icon_hex + 1, '|') : NULL;
    furi_string_set_strn(
        path, line + 1, icon_hex ? (size_t)(icon_hex - line - 1) : strlen(line + 1));
    if(furi_string_empty(path)) return;

    uint8_t icon[LOADER_MENU_CONFIG_ICON_BYTES];
    bool has_icon = name && ((size_t)(name - icon_hex - 1) == LOADER_MENU_CONFIG_ICON_BYTES * 2);
    for(size_t i = 0; has_icon && i < LOADER_MENU_CONFIG_ICON_BYTES; i++) {
        has_icon = hex_chars_to_uint8(&icon_hex[1 + i * 2], &icon[i]);
    }

    loader_menu_config_release_settings(reader);
    const LoaderMenuConfigItem item = {
        .path = furi_string_get_cstr(path),
        .name = name ? name + 1 : "",
        .icon = has_icon ? icon : NULL,
    };
    reader->callback(&item, reader->context);
    reader->pinned++;
}

/**
 * @brief Read the layout file and report every menu entry, in menu order
 *
 * Built-ins the file does not mention are reported too, so a missing file gives the default menu.
 *
 * @param storage   Storage record
 * @param callback  Called once per entry
 * @param context   Passed to the callback
 * @param icon_mode Receives the `!icon=` digit, or 0; may be NULL
 * @return false if the file exists and could not be read; the default menu is reported then
 */
static inline bool loader_menu_config_load(
    Storage* storage,
    LoaderMenuConfigCallback callback,
    void* context,
    uint8_t* icon_mode) {
    LoaderMenuConfigReader reader = {
        .callback = callback,
        .context = context,
        .slots = loader_menu_config_slot_count(),
    };
    reader.seen = calloc(reader.slots, sizeof(bool));
    if(icon_mode) *icon_mode = 0;

    const char* file_path = LOADER_MENU_CONFIG_PATH;
    if(!storage_common_exists(storage, file_path)) file_path = LOADER_MENU_CONFIG_TEMP_PATH;
    const bool exists = storage_common_exists(storage, file_path);

    Stream* stream = buffered_file_stream_alloc(storage);
    const bool opened =
        exists && buffered_file_stream_open(stream, file_path, FSAM_READ, FSOM_OPEN_EXISTING);
    if(opened) {
        FuriString* line = furi_string_alloc();
        FuriString* path = furi_string_alloc();
        while(stream_read_line(stream, line)) {
            furi_string_trim(line, "\r\n");
            const char* text = furi_string_get_cstr(line);
            if(text[0] == '+' || text[0] == '-') {
                loader_menu_config_read_builtin(&reader, text);
            } else if(text[0] == '@') {
                loader_menu_config_read_pinned(&reader, text, path);
            } else if(
                strncmp(text, "!icon=", 6) == 0 && text[6] >= '0' && text[6] <= '9' &&
                text[7] == '\0' && icon_mode) {
                *icon_mode = text[6] - '0';
            }
        }
        furi_string_free(path);
        furi_string_free(line);
    }
    buffered_file_stream_close(stream);
    stream_free(stream);

    const size_t settings = reader.slots - 1;
    for(size_t slot = 0; slot < settings; slot++) {
        if(!reader.seen[slot]) loader_menu_config_emit_slot(&reader, slot, false);
    }
    if(!reader.seen[settings]) reader.settings_held = true;
    loader_menu_config_release_settings(&reader);

    free(reader.seen);
    return opened || !exists;
}
