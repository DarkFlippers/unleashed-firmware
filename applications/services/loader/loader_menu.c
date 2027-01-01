#pragma GCC optimize ("Oz")

#include <gui/gui.h>
#include <gui/icon_i.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/menu.h>
#include <gui/modules/submenu.h>
#include <assets_icons.h>
#include <applications.h>
#include <core/memmgr_heap.h>
#include <FreeRTOS.h>
#include <task.h>
#include <toolbox/crc32_calc.h>
#include <archive/helpers/archive_favorites.h>
#ifdef APP_ARCHIVE
#include <desktop/desktop_i.h>
#endif

#include "loader.h"
#include "loader_menu.h"
#include "loader_menu_config.h"
#include "loader_menu_motion.h"
#include "loader_menu_bank.h"

#define TAG "LoaderMenu"

const char loader_menu_apps_entry[] = LOADER_APPLICATIONS_NAME;

// Menu and submenu items carry the name or path to launch in their index
static_assert(sizeof(const char*) <= sizeof(uint32_t), "A menu index must hold a pointer");

// A pinned .fap. Its menu item points at the icon and strings, so it never moves and is freed only
// after the menu has let go of it
typedef struct LoaderMenuPinnedApp {
    struct LoaderMenuPinnedApp* next;
    Icon icon;
    const uint8_t* frame;
    uint8_t frame_data[1 + LOADER_MENU_CONFIG_ICON_BYTES]; // [0] = 0: an uncompressed frame
    char strings[]; // The path, then the name
} LoaderMenuPinnedApp;

#define LOADER_MENU_MOTION_PATH EXT_PATH("apps_data/loader/menu2-motion.bin")
#define MOTION_ENUM(name, count, fps) LoaderMenuMotion##name,
enum { LOADER_MENU_MOTION_ROWS(MOTION_ENUM) LoaderMenuMotionCount };
#undef MOTION_ENUM

typedef struct {
    Icon icons[LoaderMenuMotionCount];
    const uint8_t* frames[LOADER_MENU_MOTION_FRAMES];
    uint8_t raw[LOADER_MENU_MOTION_FRAMES][1 + LOADER_MENU_CONFIG_ICON_BYTES];
} LoaderMenuMotion;

typedef struct {
    Icon icons[MENU_BANK_ICONS];
    const uint8_t* frames[MENU_BANK_FRAMES];
    uint8_t raw[MENU_BANK_RAW];
} LoaderMenuBank;

struct LoaderMenu {
    FuriThread* thread;
    void (*closed_cb)(void*);
    void* context;
    Menu* primary_menu;
    ViewDispatcher* view_dispatcher;
    LoaderMenuPinnedApp* pinned_apps;
    LoaderMenuMotion* motion;
    LoaderMenuBank* bank;
    // Any app started from the Settings list may have changed the layout: rebuild on Back from
    // the list. Started any other way, its changes show the next time the menu opens
    bool settings_app_started;
};

typedef enum {
    LoaderMenuViewPrimary,
    LoaderMenuViewSettings,
} LoaderMenuView;

typedef struct {
    LoaderMenu* loader_menu;
    Storage* storage;
    bool motion_checked;
    size_t count;
    size_t settings_position;
#ifdef APP_ARCHIVE
    bool add_archive;
#endif
} LoaderMenuBuild;

static LoaderStatus loader_menu_start(const char* name, const char* args) {
    Loader* loader = furi_record_open(RECORD_LOADER);
    LoaderStatus status = loader_start_with_gui_error(loader, name, args);
    furi_record_close(RECORD_LOADER);
    return status;
}

static void loader_menu_item_callback(void* context, uint32_t index) {
    UNUSED(context);
    loader_menu_start((const char*)index, NULL);
}

static void loader_menu_folder_callback(void* context, uint32_t index) {
    UNUSED(context);
    loader_menu_start(loader_menu_apps_entry, (const char*)index);
}

#ifdef APP_ARCHIVE
static void loader_menu_archive_callback(void* context, uint32_t index) {
    UNUSED(context);
    UNUSED(index);
    // Use the same non-loader launch as Down on the desktop: Archive can then open other apps.
    Desktop* desktop = furi_record_open(RECORD_DESKTOP);
    view_dispatcher_send_custom_event(desktop->view_dispatcher, DesktopMainEventOpenArchive);
    furi_record_close(RECORD_DESKTOP);
}
#endif

static void
    loader_menu_settings_menu_callback(void* context, InputType input_type, uint32_t index) {
    LoaderMenu* loader_menu = context;
    if(input_type == InputTypeShort) {
        if(loader_menu_start((const char*)index, NULL) == LoaderStatusOk) {
            loader_menu->settings_app_started = true;
        }
    } else if(input_type == InputTypeLong) {
        archive_favorites_handle_setting_pin_unpin((const char*)index, NULL);
    }
}

static void loader_menu_switch_to_settings(void* context, uint32_t index) {
    UNUSED(index);
    LoaderMenu* loader_menu = context;
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewSettings);
}

static uint32_t loader_menu_exit(void* context) {
    UNUSED(context);
    return VIEW_NONE;
}

// A single contiguous, optional menu allocation. Never perform I/O while scheduling is paused.
static void* loader_menu_gfx_alloc(size_t size, size_t reserve) {
    void* memory = NULL;
    vTaskSuspendAll();
    if(memmgr_heap_get_max_free_block() >= size + reserve) memory = malloc(size);
    (void)xTaskResumeAll();
    return memory;
}

// Keep the same Icon ABI used by the stock styles, including external styles.
static __attribute__((noinline)) void loader_menu_init_icons(
    Icon* icons,
    const uint8_t* const* frames,
    const uint8_t* meta,
    size_t count) {
    for(size_t i = 0; i < count; i++, meta += 2) {
        const Icon icon = {14, 14, meta[0], meta[1], frames};
        memcpy(&icons[i], &icon, sizeof(icon));
        frames += meta[0];
    }
}

static LoaderMenuBank* loader_menu_make_bank(void) {
    LoaderMenuBank* bank = loader_menu_gfx_alloc(sizeof(LoaderMenuBank), 8192U);
    if(!bank) return NULL;
    memcpy(bank->raw, menu_bank_seed, sizeof(menu_bank_seed));
    if(!loader_menu_bank_decode(
           bank->raw,
           sizeof(bank->raw),
           sizeof(menu_bank_seed),
           menu_bank_data,
           sizeof(menu_bank_data))) {
        free(bank);
        return NULL;
    }
    for(size_t i = 0; i < MENU_BANK_FRAMES; i++) {
        bank->frames[i] = bank->raw + menu_bank_ids[i] * (1 + LOADER_MENU_CONFIG_ICON_BYTES);
    }
    loader_menu_init_icons(bank->icons, bank->frames, menu_bank_meta, MENU_BANK_ICONS);
    return bank;
}

static const Icon* loader_menu_resolve_native(LoaderMenuBuild* build, const Icon* icon) {
    const LoaderMenuBank* bank = build->loader_menu->bank;
    if(bank) {
        for(size_t i = 0; i < MENU_BANK_ICONS; i++) {
            if(icon == menu_bank_icons[i]) return &bank->icons[i];
        }
    }
    return icon;
}

static void loader_menu_add_builtin(LoaderMenuBuild* build, const LoaderMenuConfigItem* item) {
    const Icon* icon = item->app_icon; // NULL: menu_add_item() gives Apps the default icon
    MenuItemCallback callback = loader_menu_item_callback;
    if(item->locked) {
        icon = &A_Settings_14;
        callback = loader_menu_switch_to_settings;
        build->settings_position = build->count;
    }
    menu_add_item(
        build->loader_menu->primary_menu,
        item->name,
        loader_menu_resolve_native(build, icon),
        (uint32_t)item->name,
        callback,
        build->loader_menu);
}

// Read at most once per build, never on a draw/timer callback. A missing, old or corrupt pack
// is not fed into the canvas decoder; categories still open and stock animations remain native.
static LoaderMenuMotion* loader_menu_load_motion(Storage* storage) {
    File* file = storage_file_alloc(storage);
    LoaderMenuMotion* motion = NULL;
    if(storage_file_open(file, LOADER_MENU_MOTION_PATH, FSAM_READ, FSOM_OPEN_EXISTING) &&
       storage_file_size(file) == sizeof(motion->raw)) {
        motion = loader_menu_gfx_alloc(sizeof(*motion), 32U);
        if(motion &&
           (storage_file_read(file, motion->raw, sizeof(motion->raw)) != sizeof(motion->raw) ||
            crc32_calc_buffer(0, motion->raw, sizeof(motion->raw)) != LOADER_MENU_MOTION_CRC32)) {
            free(motion);
            motion = NULL;
        }
    }
    storage_file_free(file);
    if(motion) {
#define MOTION_META(name, count, fps) count, fps,
        static const uint8_t meta[] = {LOADER_MENU_MOTION_ROWS(MOTION_META)};
#undef MOTION_META
        for(size_t i = 0; i < LOADER_MENU_MOTION_FRAMES; i++) motion->frames[i] = motion->raw[i];
        loader_menu_init_icons(motion->icons, motion->frames, meta, LoaderMenuMotionCount);
    }
    return motion;
}

// Identify by validated folder path, never by its editable label or old cached bitmap.
static const Icon* loader_menu_category_icon(LoaderMenuBuild* build, const char* leaf) {
#define NATIVE_CATEGORIES(X) \
    X("GPIO", A_GPIO_14) \
    X("iButton", A_iButton_14) \
    X("Infrared", A_Infrared_14) \
    X("NFC", A_NFC_14) \
    X("RFID", A_125khz_14) \
    X("Sub-GHz", A_Sub1ghz_14) \
    X("USB", A_BadUsb_14)
#define NATIVE_ICON(name, icon) &icon,
#define NATIVE_NAME(name, icon) name "\0"
#define MOTION_NAME(name, count, fps) #name "\0"
    static const Icon* const native[] = {NATIVE_CATEGORIES(NATIVE_ICON)};
    static const char names[] = NATIVE_CATEGORIES(NATIVE_NAME) LOADER_MENU_MOTION_ROWS(MOTION_NAME);
#undef MOTION_NAME
#undef NATIVE_NAME
#undef NATIVE_ICON
#undef NATIVE_CATEGORIES
    const char* name = names;
    size_t i = 0;
    for(; i < COUNT_OF(native) + LoaderMenuMotionCount; ++i, name += strlen(name) + 1) {
        if(strcasecmp(leaf, name) == 0) break;
    }
    if(i < COUNT_OF(native)) return loader_menu_resolve_native(build, native[i]);
    i -= COUNT_OF(native);
    if(i == LoaderMenuMotionCount) return NULL;
    if(!build->motion_checked) {
        build->motion_checked = true;
        build->loader_menu->motion = loader_menu_load_motion(build->storage);
    }
    LoaderMenuMotion* motion = build->loader_menu->motion;
    return motion ? &motion->icons[i] : NULL;
}

static void loader_menu_add_pinned(LoaderMenuBuild* build, const LoaderMenuConfigItem* item) {
    LoaderMenu* loader_menu = build->loader_menu;
    // The settings app always caches a name, so only a hand-edited file leaves it out
    const size_t path_size = strlen(item->path) + 1;
    const size_t name_size = strlen(item->name);
    LoaderMenuPinnedApp* app = calloc(1, sizeof(LoaderMenuPinnedApp) + path_size + name_size + 1);
    memcpy(app->strings, item->path, path_size);
    char* const name = app->strings + path_size;
    memcpy(name, item->name, name_size + 1);

    const Icon* icon = item->folder ?
                           loader_menu_category_icon(build, item->path + LOADER_MENU_APPS_PREFIX_LEN) :
                           NULL;
    if(!icon && item->icon) {
        memcpy(&app->frame_data[1], item->icon, LOADER_MENU_CONFIG_ICON_BYTES);
        app->frame = app->frame_data;
        // Icon's fields are const, so it is built whole and copied in
        const Icon pinned_icon = {
            .width = LOADER_MENU_CONFIG_ICON_SIZE,
            .height = LOADER_MENU_CONFIG_ICON_SIZE,
            .frame_count = 1,
            .frame_rate = 1,
            .frames = &app->frame,
        };
        memcpy(&app->icon, &pinned_icon, sizeof(Icon));
        icon = &app->icon;
    }

    app->next = loader_menu->pinned_apps;
    loader_menu->pinned_apps = app;
    menu_add_item(
        loader_menu->primary_menu,
        name_size ? name : app->strings,
        icon,
        (uint32_t)app->strings,
        item->folder ? loader_menu_folder_callback : loader_menu_item_callback,
        loader_menu);
}

static void loader_menu_add_config_item(const LoaderMenuConfigItem* item, void* context) {
    LoaderMenuBuild* build = context;
#ifdef APP_ARCHIVE
    if(build->add_archive) {
        build->add_archive = false;
        menu_add_item(
            build->loader_menu->primary_menu,
            FLIPPER_ARCHIVE.name,
            loader_menu_resolve_native(build, FLIPPER_ARCHIVE.icon),
            0,
            loader_menu_archive_callback,
            build->loader_menu);
        ++build->count;
    }
#endif
    if(item->hidden) return;
    if(item->path) {
        loader_menu_add_pinned(build, item);
    } else {
        loader_menu_add_builtin(build, item);
    }
    build->count++;
}

// Returns the position of Settings
static size_t loader_menu_build_menu(LoaderMenu* loader_menu) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    LoaderMenuBuild build = {.loader_menu = loader_menu, .storage = storage};
    // Return ignored: Main Menu settings reports a damaged file when opened; until then whatever
    // was read shows
    loader_menu_config_load(
        storage,
        loader_menu_add_config_item,
        &build,
        NULL,
#ifdef APP_ARCHIVE
        &build.add_archive
#else
        NULL
#endif
    );
    furi_record_close(RECORD_STORAGE);
    return build.settings_position;
}

static void loader_menu_free_pinned_apps(LoaderMenu* loader_menu) {
    LoaderMenuPinnedApp* app = loader_menu->pinned_apps;
    loader_menu->pinned_apps = NULL;
    free(loader_menu->motion);
    loader_menu->motion = NULL;
    while(app) {
        LoaderMenuPinnedApp* next = app->next;
        free(app);
        app = next;
    }
}

// Only the settings list has no previous callback, so this is Back from it
static bool loader_menu_back_from_settings(void* context) {
    LoaderMenu* loader_menu = context;
    if(loader_menu->settings_app_started) {
        loader_menu->settings_app_started = false;
        menu_reset(loader_menu->primary_menu);
        loader_menu_free_pinned_apps(loader_menu);
        menu_set_selected_item(loader_menu->primary_menu, loader_menu_build_menu(loader_menu));
    }
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);
    return true;
}

static void loader_menu_build_submenu(Submenu* submenu, LoaderMenu* loader_menu) {
    for(size_t i = 0; i < FLIPPER_EXTSETTINGS_APPS_COUNT; i++) {
        submenu_add_item_ex(
            submenu,
            FLIPPER_EXTSETTINGS_APPS[i].name,
            (uint32_t)FLIPPER_EXTSETTINGS_APPS[i].name,
            loader_menu_settings_menu_callback,
            loader_menu);
    }
    for(size_t i = 0; i < FLIPPER_SETTINGS_APPS_COUNT; i++) {
        submenu_add_item_ex(
            submenu,
            FLIPPER_SETTINGS_APPS[i].name,
            (uint32_t)FLIPPER_SETTINGS_APPS[i].name,
            loader_menu_settings_menu_callback,
            loader_menu);
    }
}

static int32_t loader_menu_thread(void* p) {
    LoaderMenu* loader_menu = p;
    furi_assert(loader_menu);

    Gui* gui = furi_record_open(RECORD_GUI);
    Submenu* settings_menu = submenu_alloc();
    loader_menu_build_submenu(settings_menu, loader_menu);

    loader_menu->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(loader_menu->view_dispatcher, loader_menu);
    view_dispatcher_set_navigation_event_callback(
        loader_menu->view_dispatcher, loader_menu_back_from_settings);

    View* primary_view = menu_get_view(loader_menu->primary_menu);
    view_set_previous_callback(primary_view, loader_menu_exit);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary, primary_view);

    View* settings_view = submenu_get_view(settings_menu);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewSettings, settings_view);
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);

    view_dispatcher_attach_to_gui(loader_menu->view_dispatcher, gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_run(loader_menu->view_dispatcher);

    if(loader_menu->closed_cb) {
        loader_menu->closed_cb(loader_menu->context);
    }

    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);
    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewSettings);
    view_dispatcher_free(loader_menu->view_dispatcher);
    submenu_free(settings_menu);
    furi_record_close(RECORD_GUI);

    return 0;
}

LoaderMenu* loader_menu_alloc(void (*closed_cb)(void*), void* context, const MenuStyle* style) {
    LoaderMenu* loader_menu = calloc(1, sizeof(LoaderMenu));
    loader_menu->closed_cb = closed_cb;
    loader_menu->context = context;
    loader_menu->bank = loader_menu_make_bank();
    loader_menu->primary_menu = menu_alloc();
    menu_set_style(loader_menu->primary_menu, style);
    loader_menu_build_menu(loader_menu);
    loader_menu->thread = furi_thread_alloc_ex(TAG, 1024, loader_menu_thread, loader_menu);
    furi_thread_start(loader_menu->thread);
    return loader_menu;
}

void loader_menu_free(LoaderMenu* loader_menu) {
    furi_assert(loader_menu);
    furi_thread_join(loader_menu->thread);
    furi_thread_free(loader_menu->thread);
    menu_free(loader_menu->primary_menu);
    free(loader_menu->bank);
    loader_menu_free_pinned_apps(loader_menu);
    free(loader_menu);
}

void loader_menu_set_style(LoaderMenu* loader_menu, const MenuStyle* style) {
    furi_assert(loader_menu);
    menu_set_style(loader_menu->primary_menu, style);
}
