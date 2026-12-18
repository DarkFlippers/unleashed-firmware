#include <gui/gui.h>
#include <gui/icon_i.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/menu.h>
#include <gui/modules/submenu.h>
#include <storage/storage.h>
#include <toolbox/compress.h>
#include <toolbox/path.h>
#include <flipper_application/flipper_application.h>
#include <assets_icons.h>
#include <applications.h>
#include <archive/helpers/archive_favorites.h>

#include "loader.h"
#include "loader_menu.h"

#define TAG                         "LoaderMenu"
#define LOADER_MENU_SETTINGS_NAME   "Settings"
#define LOADER_MENU_CONFIG_MAX_SIZE (4096U)
#define LOADER_MENU_EXT_ICON_SIZE   (14U)
#define LOADER_MENU_EXT_ICON_STRIDE ((LOADER_MENU_EXT_ICON_SIZE + 7U) / 8U)
#define LOADER_MENU_EXT_ICON_BYTES  (1U + LOADER_MENU_EXT_ICON_SIZE * LOADER_MENU_EXT_ICON_STRIDE)

typedef struct LoaderMenuExtApp {
    struct LoaderMenuExtApp* next;
    Icon icon;
    const uint8_t* frame_ptr;
    uint8_t icon_data[LOADER_MENU_EXT_ICON_BYTES];
    char* name;
    char* path;
} LoaderMenuExtApp;

typedef enum {
    LoaderMenuViewPrimary,
    LoaderMenuViewSettings,
    LoaderMenuViewSuspended,
} LoaderMenuView;

typedef enum {
    LoaderMenuEventResume,
} LoaderMenuEvent;

struct LoaderMenu {
    FuriThread* thread;
    void (*closed_cb)(void*);
    void* context;
    Menu* primary_menu;
    ViewDispatcher* view_dispatcher;
    LoaderMenuExtApp* ext_apps;
    size_t saved_position;
    LoaderMenuView active_view;
    bool unloaded;
};

static void loader_menu_free_ext_apps(LoaderMenu* loader_menu) {
    LoaderMenuExtApp* cur = loader_menu->ext_apps;
    loader_menu->ext_apps = NULL;
    while(cur) {
        LoaderMenuExtApp* next = cur->next;
        free(cur->name);
        free(cur->path);
        free(cur);
        cur = next;
    }
}

static void loader_menu_unload_primary(LoaderMenu* loader_menu) {
    loader_menu->unloaded = true;
    menu_reset(loader_menu->primary_menu);
    loader_menu_free_ext_apps(loader_menu);
}

static LoaderStatus loader_menu_start(const char* name) {
    Loader* loader = furi_record_open(RECORD_LOADER);
    LoaderStatus status = loader_start_with_gui_error(loader, name, NULL);
    furi_record_close(RECORD_LOADER);
    return status;
}

static void loader_menu_item_callback(void* context, uint32_t index) {
    LoaderMenu* loader_menu = context;
    const char* name = (const char*)index;
    const bool is_apps_browser = (strcmp(name, LOADER_APPLICATIONS_NAME) == 0);

    size_t pos = 0;
    with_view_model(
        menu_get_view(loader_menu->primary_menu),
        MenuModel * model,
        { pos = model->position; },
        false);

    if(loader_menu_start(name) == LoaderStatusOk && !is_apps_browser) {
        loader_menu->saved_position = pos;
        loader_menu->active_view = LoaderMenuViewSuspended;
        view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewSuspended);
        loader_menu_unload_primary(loader_menu);
    }
}

static void
    loader_menu_settings_menu_callback(void* context, InputType input_type, uint32_t index) {
    UNUSED(context);
    if(input_type == InputTypeShort) {
        loader_menu_start((const char*)index);
    } else if(input_type == InputTypeLong) {
        archive_favorites_handle_setting_pin_unpin((const char*)index, NULL);
    }
}

static void loader_menu_switch_to_settings(void* context, uint32_t index) {
    UNUSED(index);
    LoaderMenu* loader_menu = context;
    loader_menu->active_view = LoaderMenuViewSettings;
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewSettings);
    loader_menu_unload_primary(loader_menu);
}

static uint32_t loader_menu_exit(void* context) {
    UNUSED(context);
    return VIEW_NONE;
}

static size_t loader_menu_total_items(void) {
    return 1 + FLIPPER_APPS_COUNT + FLIPPER_EXTERNAL_APPS_COUNT + 1;
}

static const char* loader_menu_slot_name(size_t slot) {
    if(slot == 0) return LOADER_APPLICATIONS_NAME;
    slot--;
    if(slot < FLIPPER_APPS_COUNT) return FLIPPER_APPS[slot].name;
    slot -= FLIPPER_APPS_COUNT;
    if(slot < FLIPPER_EXTERNAL_APPS_COUNT) return FLIPPER_EXTERNAL_APPS[slot].name;
    return LOADER_MENU_SETTINGS_NAME;
}

static void loader_menu_add_slot(LoaderMenu* loader_menu, size_t slot) {
    const char* name;
    const Icon* icon;
    MenuItemCallback cb = loader_menu_item_callback;

    if(slot == 0) {
        name = LOADER_APPLICATIONS_NAME;
        icon = &A_Plugins_14;
    } else if(slot <= FLIPPER_APPS_COUNT) {
        const FlipperInternalApplication* app = &FLIPPER_APPS[slot - 1];
        name = app->name;
        icon = app->icon;
    } else if(slot <= FLIPPER_APPS_COUNT + FLIPPER_EXTERNAL_APPS_COUNT) {
        const FlipperExternalApplication* app =
            &FLIPPER_EXTERNAL_APPS[slot - 1 - FLIPPER_APPS_COUNT];
        name = app->name;
        icon = app->icon;
    } else {
        name = LOADER_MENU_SETTINGS_NAME;
        icon = &A_Settings_14;
        cb = loader_menu_switch_to_settings;
    }

    menu_add_item(loader_menu->primary_menu, name, icon, (uint32_t)name, cb, loader_menu);
}

static void loader_menu_render_ext_icon(
    const uint8_t* src_xbm,
    uint8_t* dst_xbm,
    LoaderMenuExtIconMode mode) {
    if(mode == LoaderMenuExtIconSmooth) {
        for(uint8_t dy = 0; dy < LOADER_MENU_EXT_ICON_SIZE; dy++) {
            const uint8_t y0 = dy * 10U;
            const uint8_t y1 = y0 + 10U;
            const uint8_t sy0 = y0 / LOADER_MENU_EXT_ICON_SIZE;
            const uint8_t sy1 = (y1 - 1U) / LOADER_MENU_EXT_ICON_SIZE;
            for(uint8_t dx = 0; dx < LOADER_MENU_EXT_ICON_SIZE; dx++) {
                const uint8_t x0 = dx * 10U;
                const uint8_t x1 = x0 + 10U;
                const uint8_t sx0 = x0 / LOADER_MENU_EXT_ICON_SIZE;
                const uint8_t sx1 = (x1 - 1U) / LOADER_MENU_EXT_ICON_SIZE;
                uint8_t area = 0;
                for(uint8_t sy = sy0; sy <= sy1; sy++) {
                    const uint8_t oy0 = MAX(y0, sy * LOADER_MENU_EXT_ICON_SIZE);
                    const uint8_t oy1 = MIN(y1, (sy + 1U) * LOADER_MENU_EXT_ICON_SIZE);
                    const uint8_t wy = oy1 - oy0;
                    for(uint8_t sx = sx0; sx <= sx1; sx++) {
                        if(src_xbm[sy * 2U + (sx >> 3)] & (1U << (sx & 7U))) {
                            const uint8_t ox0 = MAX(x0, sx * LOADER_MENU_EXT_ICON_SIZE);
                            const uint8_t ox1 = MIN(x1, (sx + 1U) * LOADER_MENU_EXT_ICON_SIZE);
                            area += wy * (ox1 - ox0);
                        }
                    }
                }
                if(area >= 50U) {
                    dst_xbm[dy * LOADER_MENU_EXT_ICON_STRIDE + (dx >> 3)] |= (1U << (dx & 7U));
                }
            }
        }
    } else if(mode == LoaderMenuExtIconFrame || mode == LoaderMenuExtIconNative) {
        for(uint8_t sy = 0; sy < 10U; sy++) {
            const uint8_t dy = sy + 2U;
            for(uint8_t sx = 0; sx < 10U; sx++) {
                if(src_xbm[sy * 2U + (sx >> 3)] & (1U << (sx & 7U))) {
                    const uint8_t dx = sx + 2U;
                    dst_xbm[dy * LOADER_MENU_EXT_ICON_STRIDE + (dx >> 3)] |= (1U << (dx & 7U));
                }
            }
        }
        if(mode == LoaderMenuExtIconFrame) {
            dst_xbm[0] = 0xFE;
            dst_xbm[1] = 0x1F;
            dst_xbm[13U * LOADER_MENU_EXT_ICON_STRIDE] = 0xFE;
            dst_xbm[13U * LOADER_MENU_EXT_ICON_STRIDE + 1] = 0x1F;
            for(uint8_t dy = 1; dy < 13U; dy++) {
                dst_xbm[dy * LOADER_MENU_EXT_ICON_STRIDE] |= 0x01;
                dst_xbm[dy * LOADER_MENU_EXT_ICON_STRIDE + 1] |= 0x20;
            }
        }
    } else {
        for(uint8_t dy = 0; dy < LOADER_MENU_EXT_ICON_SIZE; dy++) {
            const uint8_t sy = (dy * 10U + 5U) / LOADER_MENU_EXT_ICON_SIZE;
            for(uint8_t dx = 0; dx < LOADER_MENU_EXT_ICON_SIZE; dx++) {
                const uint8_t sx = (dx * 10U + 5U) / LOADER_MENU_EXT_ICON_SIZE;
                if(src_xbm[sy * 2U + (sx >> 3)] & (1U << (sx & 7U))) {
                    dst_xbm[dy * LOADER_MENU_EXT_ICON_STRIDE + (dx >> 3)] |= (1U << (dx & 7U));
                }
            }
        }
    }
}

static bool loader_menu_add_ext_app(
    LoaderMenu* loader_menu,
    Storage* storage,
    CompressIcon** ci,
    const char* path,
    LoaderMenuExtIconMode icon_mode) {
    for(LoaderMenuExtApp* cur = loader_menu->ext_apps; cur; cur = cur->next) {
        if(strcmp(cur->path, path) == 0) return false;
    }

    FuriString* fap_path = furi_string_alloc_set_str(path);
    FuriString* app_name = furi_string_alloc();
    uint8_t raw_icon[FAP_MANIFEST_MAX_ICON_SIZE];
    raw_icon[0] = 0xFF; // Sentinel: valid CompressHeader.is_compressed is 0 or 1
    uint8_t* icon_ptr = raw_icon;

    bool loaded = flipper_application_load_name_and_icon(fap_path, storage, &icon_ptr, app_name);
    furi_string_free(fap_path);

    if(!loaded) {
        furi_string_free(app_name);
        return false;
    }

    if(furi_string_empty(app_name)) {
        path_extract_filename_no_ext(path, app_name);
    }

    LoaderMenuExtApp* ext = calloc(1, sizeof(LoaderMenuExtApp));
    ext->name = strdup(furi_string_get_cstr(app_name));
    ext->path = strdup(path);
    furi_string_free(app_name);

    const Icon* menu_icon = &A_Plugins_14;
    const uint16_t comp_size = (uint16_t)raw_icon[2] | ((uint16_t)raw_icon[3] << 8);
    const bool valid_icon = (raw_icon[0] == 0U) || (raw_icon[0] == 1U && comp_size > 0U &&
                                                    comp_size <= FAP_MANIFEST_MAX_ICON_SIZE - 4U);
    if(valid_icon) {
        if(!*ci) {
            *ci = compress_icon_alloc(FAP_MANIFEST_MAX_ICON_SIZE);
        }
        uint8_t* src_xbm = NULL;
        compress_icon_decode(*ci, raw_icon, &src_xbm);

        ext->icon_data[0] = 0x00; // Uncompressed header for compress_icon_decode
        loader_menu_render_ext_icon(src_xbm, &ext->icon_data[1], icon_mode);

        ext->frame_ptr = ext->icon_data;
        const Icon icon_init = {
            .width = LOADER_MENU_EXT_ICON_SIZE,
            .height = LOADER_MENU_EXT_ICON_SIZE,
            .frame_count = 1,
            .frame_rate = 1,
            .frames = &ext->frame_ptr,
        };
        memcpy(&ext->icon, &icon_init, sizeof(Icon));
        menu_icon = &ext->icon;
    }

    ext->next = loader_menu->ext_apps;
    loader_menu->ext_apps = ext;

    menu_add_item(
        loader_menu->primary_menu,
        ext->name,
        menu_icon,
        (uint32_t)ext->path,
        loader_menu_item_callback,
        loader_menu);
    return true;
}

static size_t loader_menu_build_menu(LoaderMenu* loader_menu, size_t* out_count) {
    const size_t total = loader_menu_total_items();
    const size_t settings_slot = total - 1;
    size_t added = 0;
    size_t ext_added = 0;
    size_t settings_pos = 0;

    bool* seen = calloc(total, sizeof(bool));
    char* buf = NULL;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    if(storage_file_open(
           file, INT_PATH(LOADER_MENU_SETTINGS_FILE_NAME), FSAM_READ, FSOM_OPEN_EXISTING)) {
        uint64_t fsize = storage_file_size(file);
        if(fsize > 0 && fsize <= LOADER_MENU_CONFIG_MAX_SIZE) {
            buf = malloc((size_t)fsize + 1);
            size_t got = storage_file_read(file, buf, (size_t)fsize);
            buf[got] = '\0';
        }
        storage_file_close(file);
    }
    storage_file_free(file);

    CompressIcon* ci = NULL;
    LoaderMenuExtIconMode ext_icon_mode = LoaderMenuExtIconZoom;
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
                    ext_icon_mode = (LoaderMenuExtIconMode)m;
                }
            } else if(len > 1 && line[0] == '@') {
                if(total + ext_added < LOADER_MENU_MAX_ITEMS &&
                   loader_menu_add_ext_app(loader_menu, storage, &ci, line + 1, ext_icon_mode)) {
                    ext_added++;
                    added++;
                }
            } else if(len > 1 && (line[0] == '+' || line[0] == '-')) {
                const bool visible = (line[0] == '+');
                const char* name = line + 1;
                for(size_t slot = 0; slot < total; slot++) {
                    if(!seen[slot] && strcmp(loader_menu_slot_name(slot), name) == 0) {
                        seen[slot] = true;
                        if(visible || slot == settings_slot) {
                            if(slot == settings_slot) settings_pos = added;
                            loader_menu_add_slot(loader_menu, slot);
                            added++;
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

    if(ci) compress_icon_free(ci);
    furi_record_close(RECORD_STORAGE);

    for(size_t slot = 0; slot < total; slot++) {
        if(!seen[slot]) {
            if(slot == settings_slot) settings_pos = added;
            loader_menu_add_slot(loader_menu, slot);
            added++;
        }
    }

    free(seen);
    if(out_count) *out_count = added;
    return settings_pos;
}

static bool loader_menu_navigation_callback(void* context) {
    LoaderMenu* loader_menu = context;
    if(loader_menu->active_view == LoaderMenuViewSettings) {
        loader_menu->unloaded = false;
        size_t settings_pos = loader_menu_build_menu(loader_menu, NULL);
        menu_set_selected_item(loader_menu->primary_menu, settings_pos);
        loader_menu->active_view = LoaderMenuViewPrimary;
        view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);
    }
    return true;
}

static bool loader_menu_custom_event_callback(void* context, uint32_t event) {
    LoaderMenu* loader_menu = context;
    if(event == LoaderMenuEventResume && loader_menu->unloaded &&
       loader_menu->active_view == LoaderMenuViewSuspended) {
        size_t count = 0;
        loader_menu->unloaded = false;
        loader_menu_build_menu(loader_menu, &count);
        if(count > 0) {
            size_t pos = loader_menu->saved_position;
            if(pos >= count) pos = count - 1;
            menu_set_selected_item(loader_menu->primary_menu, pos);
        }
        loader_menu->active_view = LoaderMenuViewPrimary;
        view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);
        return true;
    }
    return false;
}

static void loader_menu_pubsub_callback(const void* message, void* context) {
    const LoaderEvent* event = message;
    LoaderMenu* loader_menu = context;
    if(event->type == LoaderEventTypeNoMoreAppsInQueue) {
        view_dispatcher_send_custom_event(loader_menu->view_dispatcher, LoaderMenuEventResume);
    }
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
    Loader* loader = furi_record_open(RECORD_LOADER);
    Submenu* settings_menu = submenu_alloc();
    View* suspended_view = view_alloc();
    loader_menu_build_submenu(settings_menu, loader_menu);

    loader_menu->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(loader_menu->view_dispatcher, loader_menu);
    view_dispatcher_set_navigation_event_callback(
        loader_menu->view_dispatcher, loader_menu_navigation_callback);
    view_dispatcher_set_custom_event_callback(
        loader_menu->view_dispatcher, loader_menu_custom_event_callback);

    View* primary_view = menu_get_view(loader_menu->primary_menu);
    view_set_previous_callback(primary_view, loader_menu_exit);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary, primary_view);

    View* settings_view = submenu_get_view(settings_menu);
    view_dispatcher_add_view(loader_menu->view_dispatcher, LoaderMenuViewSettings, settings_view);
    view_dispatcher_add_view(
        loader_menu->view_dispatcher, LoaderMenuViewSuspended, suspended_view);

    loader_menu->active_view = LoaderMenuViewPrimary;
    view_dispatcher_switch_to_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);

    FuriPubSubSubscription* subscription =
        furi_pubsub_subscribe(loader_get_pubsub(loader), loader_menu_pubsub_callback, loader_menu);

    view_dispatcher_attach_to_gui(loader_menu->view_dispatcher, gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_run(loader_menu->view_dispatcher);

    furi_pubsub_unsubscribe(loader_get_pubsub(loader), subscription);

    if(loader_menu->closed_cb) {
        loader_menu->closed_cb(loader_menu->context);
    }

    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewPrimary);
    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewSettings);
    view_dispatcher_remove_view(loader_menu->view_dispatcher, LoaderMenuViewSuspended);
    view_dispatcher_free(loader_menu->view_dispatcher);
    view_free(suspended_view);
    submenu_free(settings_menu);
    furi_record_close(RECORD_LOADER);
    furi_record_close(RECORD_GUI);

    return 0;
}

LoaderMenu* loader_menu_alloc(void (*closed_cb)(void*), void* context, const MenuStyle* style) {
    LoaderMenu* loader_menu = calloc(1, sizeof(LoaderMenu));
    loader_menu->closed_cb = closed_cb;
    loader_menu->context = context;
    loader_menu->primary_menu = menu_alloc();
    menu_set_style(loader_menu->primary_menu, style);
    loader_menu_build_menu(loader_menu, NULL);
    loader_menu->thread = furi_thread_alloc_ex(TAG, 2048, loader_menu_thread, loader_menu);
    furi_thread_start(loader_menu->thread);
    return loader_menu;
}

void loader_menu_free(LoaderMenu* loader_menu) {
    furi_assert(loader_menu);
    furi_thread_join(loader_menu->thread);
    furi_thread_free(loader_menu->thread);
    menu_free(loader_menu->primary_menu);
    loader_menu_free_ext_apps(loader_menu);
    free(loader_menu);
}

void loader_menu_set_style(LoaderMenu* loader_menu, const MenuStyle* style) {
    furi_assert(loader_menu);
    menu_set_style(loader_menu->primary_menu, style);
}
