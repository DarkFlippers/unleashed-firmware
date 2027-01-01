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
/** A save's spare copy, read only while the file exists but is not whole */
#define LOADER_MENU_CONFIG_TEMP_PATH INT_PATH(".main_menu.settings.tmp")
#define LOADER_MENU_CONFIG_END       "!end"

/** A whole active file selects Menu 2.0. Default and its spare are never replaced. */
#define LOADER_MENU_CATEGORIES_PATH EXT_PATH(".menu2")
#define LOADER_MENU_CATEGORIES_TEMP EXT_PATH(".menu2.tmp")
#define LOADER_MENU_CATEGORIES_OFF  EXT_PATH(".menu2.off")
#define LOADER_MENU_APPS_ROOT       EXT_PATH("apps")
#define LOADER_MENU_APPS_PREFIX     LOADER_MENU_APPS_ROOT "/"
#define LOADER_MENU_APPS_PREFIX_LEN (sizeof(LOADER_MENU_APPS_PREFIX) - 1U)
#define LOADER_MENU_MAX_FOLDERS     12U
#define LOADER_MENU_MAX_FOLDER_NAME 32U

/** Opens the settings list; it can be moved but not hidden, or the layout could never be undone */
#define LOADER_MENU_CONFIG_SETTINGS_NAME "Settings"

/** Most .faps the menu holds besides the built-ins */
#define LOADER_MENU_CONFIG_MAX_PINNED (30U)

/** Pinned .fap icon as cached in the file: 14x14 XBM, 2 bytes a row */
#define LOADER_MENU_CONFIG_ICON_SIZE  (14U)
#define LOADER_MENU_CONFIG_ICON_BYTES (LOADER_MENU_CONFIG_ICON_SIZE * 2U)

/** One menu entry. A built-in's name and app icon are static; path, a pinned name and icon last
 *  only during the callback */
typedef struct {
    const char* path; /**< Pinned .fap path, NULL for a built-in */
    const char* name; /**< Built-in: its name. Pinned: the cached name, may be empty */
    const uint8_t* icon; /**< Pinned: the cached icon, NULL if there is none */
    const Icon* app_icon; /**< Built-in: its menu icon, NULL for Apps and Settings */
    bool folder; /**< A direct Apps folder, not an external app */
    bool hidden; /**< Built-in the user hid */
    bool locked; /**< Settings: never hidden */
} LoaderMenuConfigItem;

typedef void (*LoaderMenuConfigCallback)(const LoaderMenuConfigItem* item, void* context);

typedef enum {
    LoaderMenuConfigReadOk, /**< The file, or the default menu when there is none */
    LoaderMenuConfigReadCopy, /**< The file is not whole; the whole copy a save left was read */
    LoaderMenuConfigReadPartial, /**< The file is not whole: what could be read, then the defaults */
    LoaderMenuConfigReadFailed, /**< Nothing could be read of the file: the default menu */
} LoaderMenuConfigRead;

/** Built-in slots: Apps, the internal apps, the menu .faps and Settings, in default order */
static inline size_t loader_menu_config_slot_count(void) {
    return 1 + FLIPPER_APPS_COUNT + FLIPPER_EXTERNAL_APPS_COUNT + 1;
}

/** Name of a built-in slot, and its icon unless the slot is Apps or Settings */
static inline const char* loader_menu_config_slot(size_t slot, const Icon** icon) {
    *icon = NULL;
    if(slot == 0) return LOADER_APPLICATIONS_NAME;
    slot--;
    if(slot < FLIPPER_APPS_COUNT) {
        *icon = FLIPPER_APPS[slot].icon;
        return FLIPPER_APPS[slot].name;
    }
    slot -= FLIPPER_APPS_COUNT;
    if(slot < FLIPPER_EXTERNAL_APPS_COUNT) {
        *icon = FLIPPER_EXTERNAL_APPS[slot].icon;
        return FLIPPER_EXTERNAL_APPS[slot].name;
    }
    return LOADER_MENU_CONFIG_SETTINGS_NAME;
}

typedef struct {
    LoaderMenuConfigCallback callback;
    void* context;
    size_t slots;
    size_t pinned;
    size_t folders;
    bool* seen;
    // Settings was read, and waits for the next entry: when nothing follows it, the built-ins the
    // file does not list go before it
    bool settings_held;
} LoaderMenuConfigReader;

static inline void
    loader_menu_config_emit_slot(LoaderMenuConfigReader* reader, size_t slot, bool hidden) {
    const bool locked = (slot == reader->slots - 1);
    LoaderMenuConfigItem item = {
        .hidden = hidden && !locked,
        .locked = locked,
    };
    item.name = loader_menu_config_slot(slot, &item.app_icon);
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
    const Icon* icon;
    for(size_t slot = 0; slot < reader->slots; slot++) {
        if(reader->seen[slot] || strcmp(loader_menu_config_slot(slot, &icon), line + 1) != 0) {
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

// Permit one ordinary child of Apps. Never interpret separators or a traversal
// path read from the SD file. Do not expose the reserved assets directory.
static inline bool loader_menu_config_is_folder(const char* path) {
    if(strncmp(path, LOADER_MENU_APPS_PREFIX, LOADER_MENU_APPS_PREFIX_LEN) != 0) return false;
    const char* leaf = path + LOADER_MENU_APPS_PREFIX_LEN;
    const size_t len = strcspn(leaf, "/\\:.");
    return len && len <= LOADER_MENU_MAX_FOLDER_NAME && !leaf[len] && leaf[len - 1] != ' ' &&
           strcasecmp(leaf, "assets") != 0;
}

static inline void loader_menu_config_read_pinned(
    LoaderMenuConfigReader* reader,
    const char* line,
    FuriString* path) {
    const bool folder = line[0] == '%';
    size_t* count = folder ? &reader->folders : &reader->pinned;
    if(*count >= (folder ? LOADER_MENU_MAX_FOLDERS : LOADER_MENU_CONFIG_MAX_PINNED)) return;
    const char* icon_hex = strchr(line, '|');
    const char* name = icon_hex ? strchr(icon_hex + 1, '|') : NULL;
    furi_string_set_strn(
        path, line + 1, icon_hex ? (size_t)(icon_hex - line - 1) : strlen(line + 1));
    // The settings app never writes more, so only a hand-edited file is cut here
    if(furi_string_empty(path) ||
       (folder && !loader_menu_config_is_folder(furi_string_get_cstr(path))))
        return;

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
        .folder = folder,
    };
    reader->callback(&item, reader->context);
    ++*count;
}

// Opens path on a stream with nothing open, not rewound after the check; true if the file ends
// with the end line
static inline bool loader_menu_config_open(Stream* stream, const char* path) {
    if(!buffered_file_stream_open(stream, path, FSAM_READ, FSOM_OPEN_EXISTING)) return false;
    char tail[sizeof(LOADER_MENU_CONFIG_END)]; // The end line with its '\n'
    return stream_seek(stream, -(int32_t)sizeof(tail), StreamOffsetFromEnd) &&
           stream_read(stream, (uint8_t*)tail, sizeof(tail)) == sizeof(tail) &&
           memcmp(tail, LOADER_MENU_CONFIG_END "\n", sizeof(tail)) == 0;
}

// Opens what a load reads: the file, or the whole copy a save left when the file is not whole.
// False if there is no file. The stream needs closing either way
static inline bool loader_menu_config_open_layout(
    Stream* stream,
    bool* copy,
    const char* path,
    const char* backup) {
    *copy = false;
    if(loader_menu_config_open(stream, path)) return true;
    // Only a missing file is an unset layout rather than damage: take the open's error before
    // another call replaces it
    if(buffered_file_stream_get_error(stream) == FSE_NOT_EXIST) return false;
    buffered_file_stream_close(stream);
    *copy = loader_menu_config_open(stream, backup);
    if(!*copy) {
        // What can be read of the file
        buffered_file_stream_close(stream);
        buffered_file_stream_open(stream, path, FSAM_READ, FSOM_OPEN_EXISTING);
    }
    return true;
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
 * @param categories Reports whether the whole SD category profile is active, or NULL
 * @return what was read
 */
static inline LoaderMenuConfigRead loader_menu_config_load(
    Storage* storage,
    LoaderMenuConfigCallback callback,
    void* context,
    uint8_t* icon_mode,
    bool* categories) {
    LoaderMenuConfigReader reader = {
        .callback = callback,
        .context = context,
        .slots = loader_menu_config_slot_count(),
    };
    reader.seen = calloc(reader.slots, sizeof(bool));
    if(icon_mode) *icon_mode = 0;

    Stream* stream = buffered_file_stream_alloc(storage);
    bool copy = false;
    const bool active = loader_menu_config_open(stream, LOADER_MENU_CATEGORIES_PATH);
    if(!active) buffered_file_stream_close(stream);
    if(categories) *categories = active;
    LoaderMenuConfigRead result = LoaderMenuConfigReadOk;
    if(active || loader_menu_config_open_layout(
                     stream, &copy, LOADER_MENU_CONFIG_PATH, LOADER_MENU_CONFIG_TEMP_PATH)) {
        stream_rewind(stream);
        FuriString* line = furi_string_alloc();
        FuriString* path = furi_string_alloc();
        // No error check after the loop: a failed read delivers nothing past the failure, so
        // reaching the end line means every line before it was read
        result = LoaderMenuConfigReadFailed;
        while(stream_read_line(stream, line)) {
            // A line without its '\n' is where a damaged file was cut, so it is only part of one
            if(!furi_string_end_with_str(line, "\n")) break;
            furi_string_trim(line, "\r\n");
            const char* text = furi_string_get_cstr(line);
            if(strcmp(text, LOADER_MENU_CONFIG_END) == 0) {
                result = copy ? LoaderMenuConfigReadCopy : LoaderMenuConfigReadOk;
                break;
            }
            result = LoaderMenuConfigReadPartial;
            if(text[0] == '+' || text[0] == '-') {
                loader_menu_config_read_builtin(&reader, text);
            } else if(text[0] == '@' || (active && text[0] == '%')) {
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
    if(reader.settings_held || !reader.seen[settings]) {
        loader_menu_config_emit_slot(&reader, settings, false);
    }

    free(reader.seen);
    return result;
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
    const char* name,
    bool folder) {
    char hex[LOADER_MENU_CONFIG_ICON_BYTES * 2 + 1] = {0};
    if(icon) uint8_to_hex_chars(icon, (uint8_t*)hex, LOADER_MENU_CONFIG_ICON_BYTES * 2);
    furi_string_cat_printf(
        layout, "%c%s|%s|%.*s\n", folder ? '%' : '@', path, hex, (int)strcspn(name, "\r\n"), name);
}

static inline void loader_menu_config_finish(FuriString* layout) {
    furi_string_cat_str(layout, LOADER_MENU_CONFIG_END "\n");
}

static inline bool
    loader_menu_config_write(Storage* storage, const char* path, const FuriString* layout) {
    const size_t size = furi_string_size(layout);
    File* file = storage_file_alloc(storage);
    size_t written = 0;
    if(storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        written = storage_file_write(file, furi_string_get_cstr(layout), size);
    }
    FS_Error error = storage_file_get_error(file); // The close replaces it
    // FatFS writes the last sector and the file size only on close
    const bool saved = storage_file_close(file) && written == size;
    if(!saved) {
        if(error == FSE_OK) error = storage_file_get_error(file);
        // A full card is a short write with no error
        FURI_LOG_E(
            LOADER_MENU_CONFIG_TAG,
            "%s: %zu of %zu bytes, %s",
            path,
            written,
            size,
            filesystem_api_error_get_desc(error));
    }
    storage_file_free(file);
    return saved;
}

/**
 * @brief Save a finished layout
 *
 * The copy is written first, so a failed save never destroys the last whole layout; when the copy
 * is that layout, only the file is written. storage_common_rename() would not do: it removes the
 * file first, and a load takes a missing file for an unset layout.
 *
 * @return false if the file was not saved
 */
static inline bool
    loader_menu_config_save(Storage* storage, const FuriString* layout, bool categories) {
    const char* path = categories ? LOADER_MENU_CATEGORIES_PATH : LOADER_MENU_CONFIG_PATH;
    const char* backup = categories ? LOADER_MENU_CATEGORIES_TEMP : LOADER_MENU_CONFIG_TEMP_PATH;
    // While a load reads the copy, it is the only whole layout: write only the file
    Stream* stream = buffered_file_stream_alloc(storage);
    bool copy;
    loader_menu_config_open_layout(stream, &copy, path, backup);
    buffered_file_stream_close(stream);
    stream_free(stream);

    if((!copy && !loader_menu_config_write(storage, backup, layout)) ||
       !loader_menu_config_write(storage, path, layout)) {
        return false;
    }
    if(!storage_simply_remove(storage, backup)) {
        FURI_LOG_W(LOADER_MENU_CONFIG_TAG, "Spare copy left");
    }
    return true;
}
