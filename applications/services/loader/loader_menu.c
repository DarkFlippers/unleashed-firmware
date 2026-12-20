#include <gui/gui.h>
#include <gui/icon_i.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/menu_i.h>
#include <gui/modules/submenu.h>
#include <assets_icons.h>
#include <applications.h>
#include <archive/helpers/archive_favorites.h>

#include "loader.h"
#include "loader_menu.h"
#define LOADER_MENU_CATEGORY_ICONS
#include "loader_menu_config.h"

#define TAG "LoaderMenu"

// Menu and submenu items carry the name or path to launch in their index
static_assert(sizeof(const char*) <= sizeof(uint32_t), "A menu index must hold a pointer");

// A pinned .fap. Its menu item points at the icon and strings, so it never moves and is freed only
// after the menu has let go of it
typedef struct LoaderMenuPinnedApp {
    struct LoaderMenuPinnedApp* next;
    Icon icon;
    const uint8_t* frame;
    uint8_t frame_data[1 + LOADER_MENU_CONFIG_ICON_BYTES]; // [0] = 0: an uncompressed frame
    char* name; // Points into strings, after the path
    char strings[]; // The path, then the name
} LoaderMenuPinnedApp;

struct LoaderMenu {
    FuriThread* thread;
    void (*closed_cb)(void*);
    void* context;
    Menu* primary_menu;
    ViewDispatcher* view_dispatcher;
    LoaderMenuPinnedApp* pinned_apps;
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
    size_t count;
    size_t settings_position;
    bool categories;
} LoaderMenuBuild;

static LoaderStatus loader_menu_start(const char* name) {
    Loader* loader = furi_record_open(RECORD_LOADER);
    LoaderStatus status = loader_start_with_gui_error(loader, name, NULL);
    furi_record_close(RECORD_LOADER);
    return status;
}

const char* loader_menu_resolve_category(const char* args) {
    if(args) {
        for(size_t i = 0; i < COUNT_OF(loader_menu_category_labels); i++) {
            const char* label = loader_menu_category_labels[i];
            if(strcmp(args, label) == 0) return label;
        }
    }
    return NULL;
}

static void loader_menu_category_callback(void* context, uint32_t index) {
    UNUSED(context);
    Loader* loader = furi_record_open(RECORD_LOADER);
    loader_start_detached_with_gui_error(loader, LOADER_APPLICATIONS_NAME, (const char*)index);
    furi_record_close(RECORD_LOADER);
}

static void loader_menu_item_callback(void* context, uint32_t index) {
    UNUSED(context);
    loader_menu_start((const char*)index);
}

static void
    loader_menu_settings_menu_callback(void* context, InputType input_type, uint32_t index) {
    LoaderMenu* loader_menu = context;
    if(input_type == InputTypeShort) {
        if(loader_menu_start((const char*)index) == LoaderStatusOk) {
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

static void loader_menu_add_builtin(LoaderMenuBuild* build, const LoaderMenuConfigItem* item) {
    const Icon* icon = item->app_icon;
    MenuItemCallback callback = build->categories ? loader_menu_category_callback :
                                                    loader_menu_item_callback;
    if(item->locked) {
        icon = &A_Settings_14;
        callback = loader_menu_switch_to_settings;
        build->settings_position = build->count;
    }
    menu_add_item(
        build->loader_menu->primary_menu,
        item->name,
        icon,
        (uint32_t)item->name,
        callback,
        build->loader_menu);
}

static void loader_menu_add_pinned(LoaderMenuBuild* build, const LoaderMenuConfigItem* item) {
    LoaderMenu* loader_menu = build->loader_menu;
    // The settings app always caches a name, so only a hand-edited file leaves it out
    const char* name = item->name[0] ? item->name : item->path;
    const size_t path_size = strlen(item->path) + 1;
    LoaderMenuPinnedApp* app =
        calloc(1, sizeof(LoaderMenuPinnedApp) + path_size + strlen(name) + 1);
    memcpy(app->strings, item->path, path_size);
    app->name = &app->strings[path_size];
    strcpy(app->name, name);

    const Icon* icon = &A_Plugins_14;
    if(item->icon) {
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
        app->name,
        icon,
        (uint32_t)app->strings,
        loader_menu_item_callback,
        loader_menu);
}

static void loader_menu_add_config_item(const LoaderMenuConfigItem* item, void* context) {
    LoaderMenuBuild* build = context;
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
    LoaderMenuBuild build = {.loader_menu = loader_menu};
    Storage* storage = furi_record_open(RECORD_STORAGE);
    // Return ignored: Main Menu settings reports a damaged file when opened; until then whatever
    // was read shows
    build.categories = loader_menu_config_categories(storage);
    loader_menu_config_load(storage, loader_menu_add_config_item, &build, NULL, build.categories);
    furi_record_close(RECORD_STORAGE);
    return build.settings_position;
}

static void loader_menu_free_pinned_apps(LoaderMenu* loader_menu) {
    LoaderMenuPinnedApp* app = loader_menu->pinned_apps;
    loader_menu->pinned_apps = NULL;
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
    loader_menu->primary_menu = menu_alloc_sized(
        MAX(loader_menu_config_slot_count(false), loader_menu_config_slot_count(true)));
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
    loader_menu_free_pinned_apps(loader_menu);
    free(loader_menu);
}

void loader_menu_set_style(LoaderMenu* loader_menu, const MenuStyle* style) {
    furi_assert(loader_menu);
    menu_set_style(loader_menu->primary_menu, style);
}
