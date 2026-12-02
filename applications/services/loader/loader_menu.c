#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/menu.h>
#include <gui/modules/submenu.h>
#include <assets_icons.h>
#include <applications.h>
#include <archive/helpers/archive_favorites.h>

#include "loader.h"
#include "loader_menu.h"
#include "loader_applications_i.h"

#define TAG                            "LoaderMenu"
#define LOADER_MENU_MAX_CATEGORIES     32
#define LOADER_MENU_CATEGORY_NAME_SIZE 256

struct LoaderMenu {
    FuriThread* thread;
    void (*closed_cb)(void*);
    void* context;
    Menu* primary_menu;
    ViewDispatcher* view_dispatcher;
    Submenu* category_menu;
    const char* active_category;
    char** categories;
    size_t category_count;
};

typedef enum {
    LoaderMenuViewPrimary,
    LoaderMenuViewSettings,
    LoaderMenuViewCategory,
} LoaderMenuView;

static void loader_menu_start(const char* name, const char* args) {
    Loader* loader = furi_record_open(RECORD_LOADER);
    loader_start_with_gui_error(loader, name, args);
    furi_record_close(RECORD_LOADER);
}

static void loader_menu_apps_callback(void* context, uint32_t index) {
    UNUSED(context);
    const char* name = FLIPPER_APPS[index].name;
    loader_menu_start(name, NULL);
}

static void loader_menu_external_apps_callback(void* context, uint32_t index) {
    UNUSED(context);
    const char* path = FLIPPER_EXTERNAL_APPS[index].name;
    loader_menu_start(path, NULL);
}

static void loader_menu_applications_callback(void* context, uint32_t index) {
    UNUSED(index);
    UNUSED(context);
    const char* name = LOADER_APPLICATIONS_NAME;
    loader_menu_start(name, NULL);
}

static void
    loader_menu_settings_menu_callback(void* context, InputType input_type, uint32_t index) {
    UNUSED(context);
    if(input_type == InputTypeShort) {
        loader_menu_start((const char*)index, NULL);
    } else if(input_type == InputTypeLong) {
        archive_favorites_handle_setting_pin_unpin((const char*)index, NULL);
    }
}

static void loader_menu_switch_to_settings(void* context, uint32_t index) {
    UNUSED(index);
    LoaderMenu* loader_menu = context;
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewSettings);
}

static uint32_t loader_menu_switch_to_primary(void* context) {
    UNUSED(context);
    return LoaderMenuViewPrimary;
}

static uint32_t loader_menu_exit(void* context) {
    UNUSED(context);
    return VIEW_NONE;
}

static const char* loader_menu_internal_category(const FlipperInternalApplication* app) {
    return strcmp(app->appid, "subghz") == 0 ? "Sub-GHz" : NULL;
}

// A launcher entry belongs to a category only if its file is directly in that folder.
static bool
    loader_menu_external_in_category(const FlipperExternalApplication* app, const char* name) {
    const size_t prefix = sizeof(LOADER_APPS_CATEGORY_PREFIX) - 1;
    if(strncmp(app->path, LOADER_APPS_CATEGORY_PREFIX, prefix) != 0) return false;
    const char* folder = app->path + prefix;
    const char* slash = strchr(folder, '/');
    if(!slash || !slash[1] || strchr(slash + 1, '/')) return false;
    const size_t length = slash - folder;
    return strlen(name) == length && strncasecmp(folder, name, length) == 0;
}

// Use exactly the same ordering for the category icon and the tool list.
static const Icon* loader_menu_category_tools(LoaderMenu* menu, const char* name, bool fill) {
    const Icon* first_icon = NULL;
    for(size_t i = 0; i < FLIPPER_APPS_COUNT; ++i) {
        const FlipperInternalApplication* app = &FLIPPER_APPS[i];
        const char* category = loader_menu_internal_category(app);
        if(category && strcasecmp(category, name) == 0) {
            if(!fill) return app->icon ? app->icon : &A_Plugins_14;
            submenu_add_item(menu->category_menu, app->name, i, loader_menu_apps_callback, menu);
            if(!first_icon) first_icon = app->icon ? app->icon : &A_Plugins_14;
        }
    }
    for(size_t i = 0; i < FLIPPER_EXTERNAL_APPS_COUNT; ++i) {
        const FlipperExternalApplication* app = &FLIPPER_EXTERNAL_APPS[i];
        if(loader_menu_external_in_category(app, name)) {
            if(!fill) return app->icon ? app->icon : &A_Plugins_14;
            submenu_add_item(
                menu->category_menu, app->name, i, loader_menu_external_apps_callback, menu);
            if(!first_icon) first_icon = app->icon ? app->icon : &A_Plugins_14;
        }
    }
    return first_icon;
}

static const Icon* loader_menu_category_icon(const char* name) {
    const Icon* icon = loader_menu_category_tools(NULL, name, false);
    if(icon) return icon;
    if(strcasecmp(name, "Bluetooth") == 0) return &A_BluetoothCategory_14;
    if(strcasecmp(name, "Games") == 0) return &A_GamesCategory_14;
    if(strcasecmp(name, "Media") == 0) return &A_MediaCategory_14;
    if(strcasecmp(name, "Scripts") == 0) return &A_ScriptsCategory_14;
    return &A_Plugins_14;
}

static void loader_menu_open_category_folder(void* context, uint32_t index) {
    UNUSED(index);
    LoaderMenu* menu = context;
    FuriString* path =
        furi_string_alloc_printf(LOADER_APPS_CATEGORY_PREFIX "%s", menu->active_category);
    loader_menu_start(LOADER_APPLICATIONS_NAME, furi_string_get_cstr(path));
    furi_string_free(path);
}

static void loader_menu_category_callback(void* context, uint32_t index) {
    LoaderMenu* menu = context;
    if(index >= menu->category_count) return;

    const char* name = menu->categories[index];
    menu->active_category = name;
    submenu_reset(menu->category_menu);
    if(!loader_menu_category_tools(menu, name, true)) {
        loader_menu_open_category_folder(menu, 0);
        return;
    }

    submenu_set_header(menu->category_menu, name);
    submenu_add_item(
        menu->category_menu, "Browse folder", 0, loader_menu_open_category_folder, menu);
    view_dispatcher_switch_to_view(menu->view_dispatcher, LoaderMenuViewCategory);
}

static bool loader_menu_has_category(const LoaderMenu* menu, const char* name) {
    if(!name) return false;
    for(size_t i = 0; i < menu->category_count; ++i) {
        if(strcasecmp(menu->categories[i], name) == 0) return true;
    }
    return false;
}

static int loader_menu_compare_categories(const void* a, const void* b) {
    return strcasecmp(*(char* const*)a, *(char* const*)b);
}

static void loader_menu_read_categories(LoaderMenu* menu) {
    char* name = malloc(LOADER_MENU_CATEGORY_NAME_SIZE);
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* dir = storage_file_alloc(storage);
    FileInfo info;
    if(storage_dir_open(dir, LOADER_APPS_PATH)) {
        while(menu->category_count < LOADER_MENU_MAX_CATEGORIES &&
              storage_dir_read(dir, &info, name, LOADER_MENU_CATEGORY_NAME_SIZE)) {
            if(!file_info_is_dir(&info) || !loader_apps_category_name_valid(name) ||
               loader_menu_has_category(menu, name))
                continue;
            menu->categories[menu->category_count++] = strdup(name);
        }
        storage_dir_close(dir);
    }
    storage_file_free(dir);
    furi_record_close(RECORD_STORAGE);
    free(name);
    qsort(menu->categories, menu->category_count, sizeof(char*), loader_menu_compare_categories);
}

static void loader_menu_build_menu(LoaderMenu* loader_menu) {
    Menu* menu = loader_menu->primary_menu;
    size_t i = 0;

    menu_add_item(
        menu,
        LOADER_APPLICATIONS_NAME,
        &A_Plugins_14,
        i++,
        loader_menu_applications_callback,
        loader_menu);

    for(i = 0; i < FLIPPER_APPS_COUNT; i++) {
        if(loader_menu_has_category(loader_menu, loader_menu_internal_category(&FLIPPER_APPS[i])))
            continue;
        menu_add_item(
            menu,
            FLIPPER_APPS[i].name,
            FLIPPER_APPS[i].icon,
            i,
            loader_menu_apps_callback,
            loader_menu);
    }

    for(i = 0; i < FLIPPER_EXTERNAL_APPS_COUNT; i++) {
        bool grouped = false;
        for(size_t j = 0; j < loader_menu->category_count && !grouped; ++j) {
            grouped = loader_menu_external_in_category(
                &FLIPPER_EXTERNAL_APPS[i], loader_menu->categories[j]);
        }
        if(grouped) continue;
        menu_add_item(
            menu,
            FLIPPER_EXTERNAL_APPS[i].name,
            FLIPPER_EXTERNAL_APPS[i].icon,
            i,
            loader_menu_external_apps_callback,
            loader_menu);
    }

    for(size_t j = 0; j < loader_menu->category_count; ++j) {
        const char* name = loader_menu->categories[j];
        menu_add_item(
            menu,
            name,
            loader_menu_category_icon(name),
            j,
            loader_menu_category_callback,
            loader_menu);
    }

    menu_add_item(
        menu, "Settings", &A_Settings_14, i++, loader_menu_switch_to_settings, loader_menu);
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

    loader_menu_read_categories(loader_menu);
    loader_menu_build_menu(loader_menu);

    Gui* gui = furi_record_open(RECORD_GUI);
    Submenu* settings_menu = submenu_alloc();
    loader_menu_build_submenu(settings_menu, loader_menu);

    loader_menu->view_dispatcher = view_dispatcher_alloc();

    View* primary_view = menu_get_view(loader_menu->primary_menu);
    view_set_previous_callback(primary_view, loader_menu_exit);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary, primary_view);

    View* settings_view = submenu_get_view(settings_menu);
    view_set_previous_callback(settings_view, loader_menu_switch_to_primary);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewSettings, settings_view);
    View* category_view = submenu_get_view(loader_menu->category_menu);
    view_set_previous_callback(category_view, loader_menu_switch_to_primary);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewCategory, category_view);
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);

    view_dispatcher_attach_to_gui(loader_menu->view_dispatcher, gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_run(loader_menu->view_dispatcher);

    if(loader_menu->closed_cb) {
        loader_menu->closed_cb(loader_menu->context);
    }

    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);
    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewSettings);
    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewCategory);
    view_dispatcher_free(loader_menu->view_dispatcher);
    submenu_free(settings_menu);
    furi_record_close(RECORD_GUI);

    return 0;
}

LoaderMenu* loader_menu_alloc(void (*closed_cb)(void*), void* context, const MenuStyle* style) {
    LoaderMenu* loader_menu = malloc(sizeof(LoaderMenu));
    loader_menu->closed_cb = closed_cb;
    loader_menu->context = context;
    loader_menu->primary_menu = menu_alloc();
    menu_set_style(loader_menu->primary_menu, style);
    loader_menu->category_count = 0;
    loader_menu->categories = malloc(LOADER_MENU_MAX_CATEGORIES * sizeof(char*));
    loader_menu->category_menu = submenu_alloc();
    loader_menu->thread = furi_thread_alloc_ex(TAG, 1024, loader_menu_thread, loader_menu);
    furi_thread_start(loader_menu->thread);
    return loader_menu;
}

void loader_menu_free(LoaderMenu* loader_menu) {
    furi_assert(loader_menu);
    furi_thread_join(loader_menu->thread);
    furi_thread_free(loader_menu->thread);
    menu_free(loader_menu->primary_menu);
    submenu_free(loader_menu->category_menu);
    for(size_t i = 0; i < loader_menu->category_count; ++i) {
        free(loader_menu->categories[i]);
    }
    free(loader_menu->categories);
    free(loader_menu);
}

void loader_menu_set_style(LoaderMenu* loader_menu, const MenuStyle* style) {
    furi_assert(loader_menu);
    menu_set_style(loader_menu->primary_menu, style);
}
