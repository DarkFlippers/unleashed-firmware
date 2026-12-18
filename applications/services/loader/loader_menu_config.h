/**
 * @file loader_menu_config.h
 * @brief Main menu layout file: read by the loader menu, written by the Main Menu settings app
 *
 * Header-only, so the settings .fap compiles the same code without a firmware export. One entry
 * per line, in menu order:
 * - `!icon=<digit>`: how the settings app renders pinned icons; the loader ignores it
 * - `+<name>` / `-<name>`: a built-in item, shown / hidden
 * - `@<path>|<icon>|<name>`: a pinned .fap with the name and 14x14 menu icon (hex XBM, may be
 *   empty) the settings app cached, so that building the menu never parses an ELF
 * - `!end`: always the last line, so that a file cut short is told apart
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

#define LOADER_MENU_CONFIG_TAG "LoaderMenuConfig"

#define LOADER_MENU_CONFIG_PATH      INT_PATH(".main_menu.settings")
/** A save writes this copy first and removes it once the file itself is complete */
#define LOADER_MENU_CONFIG_TEMP_PATH INT_PATH(".main_menu.settings.tmp")
#define LOADER_MENU_CONFIG_END       "!end"

/** Opens the settings list; it can be moved but not hidden, or the layout could never be undone */
#define LOADER_MENU_CONFIG_SETTINGS_NAME "Settings"

/** Most .faps the menu holds besides the built-ins */
#define LOADER_MENU_CONFIG_MAX_PINNED (30U)

/** Pinned .fap icon as cached in the file: 14x14 XBM, 2 bytes a row */
#define LOADER_MENU_CONFIG_ICON_SIZE  (14U)
#define LOADER_MENU_CONFIG_ICON_BYTES (LOADER_MENU_CONFIG_ICON_SIZE * 2U)

/** One menu entry. A built-in's name is static; path, a pinned name and icon last only during the
 *  callback */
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
    // Settings was read, and waits for the next entry: when nothing follows it, the built-ins the
    // file does not list go before it
    bool settings_held;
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
    const char* icon_hex = strchr(line, '|');
    const char* name = icon_hex ? strchr(icon_hex + 1, '|') : NULL;
    furi_string_set_strn(
        path, line + 1, icon_hex ? (size_t)(icon_hex - line - 1) : strlen(line + 1));
    if(furi_string_empty(path)) return;
    if(reader->pinned >= LOADER_MENU_CONFIG_MAX_PINNED) {
        FURI_LOG_W(
            LOADER_MENU_CONFIG_TAG, "Menu full, leaving out %s", furi_string_get_cstr(path));
        return;
    }

    uint8_t icon[LOADER_MENU_CONFIG_ICON_BYTES];
    bool has_icon = name && ((size_t)(name - icon_hex - 1) == LOADER_MENU_CONFIG_ICON_BYTES * 2);
    for(size_t i = 0; has_icon && i < LOADER_MENU_CONFIG_ICON_BYTES; i++) {
        has_icon = hex_char_to_uint8(icon_hex[1 + i * 2], icon_hex[2 + i * 2], &icon[i]);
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

typedef enum {
    LoaderMenuConfigFileMissing,
    LoaderMenuConfigFileUnreadable,
    LoaderMenuConfigFileCutShort, // Open, but without the end line
    LoaderMenuConfigFileComplete, // Open
} LoaderMenuConfigFile;

static inline LoaderMenuConfigFile
    loader_menu_config_open(Storage* storage, Stream* stream, const char* path) {
    if(!buffered_file_stream_open(stream, path, FSAM_READ, FSOM_OPEN_EXISTING)) {
        buffered_file_stream_close(stream);
        return storage_common_stat(storage, path, NULL) == FSE_NOT_EXIST ?
                   LoaderMenuConfigFileMissing :
                   LoaderMenuConfigFileUnreadable;
    }
    char tail[sizeof(LOADER_MENU_CONFIG_END)]; // The end line with its '\n'
    const bool complete = stream_seek(stream, -(int32_t)sizeof(tail), StreamOffsetFromEnd) &&
                          stream_read(stream, (uint8_t*)tail, sizeof(tail)) == sizeof(tail) &&
                          memcmp(tail, LOADER_MENU_CONFIG_END "\n", sizeof(tail)) == 0;
    stream_rewind(stream);
    return complete ? LoaderMenuConfigFileComplete : LoaderMenuConfigFileCutShort;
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
 * @return false if the file is damaged or cannot be read; what could be read of it is reported,
 *         then the rest of the default menu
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

    Stream* stream = buffered_file_stream_alloc(storage);
    LoaderMenuConfigFile file = loader_menu_config_open(storage, stream, LOADER_MENU_CONFIG_PATH);
    if(file != LoaderMenuConfigFileComplete && file != LoaderMenuConfigFileMissing) {
        // A save that failed on the file itself leaves a complete copy
        buffered_file_stream_close(stream);
        if(loader_menu_config_open(storage, stream, LOADER_MENU_CONFIG_TEMP_PATH) ==
           LoaderMenuConfigFileComplete) {
            FURI_LOG_W(LOADER_MENU_CONFIG_TAG, "Layout damaged, reading the copy");
            file = LoaderMenuConfigFileComplete;
        } else if(file == LoaderMenuConfigFileCutShort) {
            buffered_file_stream_close(stream);
            loader_menu_config_open(storage, stream, LOADER_MENU_CONFIG_PATH);
        }
    }

    bool read = (file == LoaderMenuConfigFileComplete || file == LoaderMenuConfigFileMissing);
    if(file == LoaderMenuConfigFileComplete || file == LoaderMenuConfigFileCutShort) {
        FuriString* line = furi_string_alloc();
        FuriString* path = furi_string_alloc();
        while(stream_read_line(stream, line)) {
            // A line without its '\n' is where a damaged file was cut, so it is only part of one
            if(!furi_string_end_with_str(line, "\n")) break;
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
        // stream_read_line() stops the same way on the end of the file and on a read error
        if(buffered_file_stream_get_error(stream) != FSE_OK) read = false;
        furi_string_free(path);
        furi_string_free(line);
    }
    buffered_file_stream_close(stream);
    stream_free(stream);
    if(!read) FURI_LOG_W(LOADER_MENU_CONFIG_TAG, "Layout damaged or unreadable");

    const size_t settings = reader.slots - 1;
    for(size_t slot = 0; slot < settings; slot++) {
        if(!reader.seen[slot]) loader_menu_config_emit_slot(&reader, slot, false);
    }
    if(reader.settings_held || !reader.seen[settings]) {
        loader_menu_config_emit_slot(&reader, settings, false);
    }

    free(reader.seen);
    return read;
}

/** Starts a layout; entries follow in menu order, then loader_menu_config_finish() */
static inline void loader_menu_config_begin(FuriString* layout, uint8_t icon_mode) {
    furi_string_printf(layout, "!icon=%u\n", icon_mode);
}

static inline void
    loader_menu_config_add_builtin(FuriString* layout, const char* name, bool hidden) {
    furi_string_cat_printf(layout, "%c%s\n", hidden ? '-' : '+', name);
}

/** @param icon a 14x14 menu icon, or NULL. @param name ends at a line break */
static inline void loader_menu_config_add_pinned(
    FuriString* layout,
    const char* path,
    const uint8_t* icon,
    const char* name) {
    char hex[LOADER_MENU_CONFIG_ICON_BYTES * 2 + 1] = {0};
    if(icon) uint8_to_hex_chars(icon, (uint8_t*)hex, LOADER_MENU_CONFIG_ICON_BYTES * 2);
    furi_string_cat_printf(layout, "@%s|%s|%.*s\n", path, hex, (int)strcspn(name, "\r\n"), name);
}

static inline void loader_menu_config_finish(FuriString* layout) {
    furi_string_cat_str(layout, LOADER_MENU_CONFIG_END "\n");
}

static inline bool
    loader_menu_config_write(Storage* storage, const char* path, const FuriString* layout) {
    const size_t size = furi_string_size(layout);
    File* file = storage_file_alloc(storage);
    bool written = storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS) &&
                   storage_file_write(file, furi_string_get_cstr(layout), size) == size;
    // FatFS writes the last sector and the file size only on close
    written = storage_file_close(file) && written;
    storage_file_free(file);
    return written;
}

/**
 * @brief Save a finished layout
 *
 * Writes the copy, then the file itself, and removes the copy only then: a failed save leaves one
 * of them complete. storage_common_rename() would not, as it is a copy that ignores its own close.
 *
 * @return false if the file was not saved
 */
static inline bool loader_menu_config_save(Storage* storage, const FuriString* layout) {
    if(!loader_menu_config_write(storage, LOADER_MENU_CONFIG_TEMP_PATH, layout) ||
       !loader_menu_config_write(storage, LOADER_MENU_CONFIG_PATH, layout)) {
        FURI_LOG_E(LOADER_MENU_CONFIG_TAG, "Cannot save %s", LOADER_MENU_CONFIG_PATH);
        return false;
    }
    storage_common_remove(storage, LOADER_MENU_CONFIG_TEMP_PATH);
    return true;
}
