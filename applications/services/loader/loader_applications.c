#include "loader.h"
#include "loader_applications.h"
#include "loader_recent.h"
#include <applications.h>
#include <flipper_application/flipper_application.h>
#include <assets_icons.h>
#include <gui/gui.h>
#include <gui/view_holder.h>
#include <gui/modules/file_browser_i.h>
#include <gui/modules/submenu.h>
#ifdef APP_ARCHIVE
#include <archive/archive.h>
#endif
#include <dolphin/dolphin.h>
#include <lib/toolbox/path.h>

#define TAG "LoaderApplications"

#define APPS_PATH       EXT_PATH("apps")
#define PATH_QUEUE_SIZE 4

struct LoaderApplications {
    FuriThread* thread;
    void (*closed_cb)(void*);
    void* context;
    const char* mode;
};

static int32_t loader_applications_thread(void* p);

LoaderApplications*
    loader_applications_alloc(void (*closed_cb)(void*), void* context, const char* mode) {
    LoaderApplications* loader_applications = malloc(sizeof(LoaderApplications));
    loader_applications->thread = furi_thread_alloc_ex(
        TAG,
#ifdef APP_ARCHIVE
        mode && strcmp(mode, "Archive") == 0 ? FLIPPER_ARCHIVE.stack_size :
#endif
                                               1280,
        loader_applications_thread,
        loader_applications);
    loader_applications->closed_cb = closed_cb;
    loader_applications->context = context;
    loader_applications->mode = mode; // NULL or a firmware-owned menu label
    furi_thread_start(loader_applications->thread);
    return loader_applications;
}

void loader_applications_free(LoaderApplications* loader_applications) {
    furi_assert(loader_applications);
    furi_thread_join(loader_applications->thread);
    furi_thread_free(loader_applications->thread);
    free(loader_applications);
}

typedef struct {
    FuriString* selected_path;

    Storage* storage;
    Loader* loader;
    // Not a ViewDispatcher: its input callback blocks the GUI thread once its queue
    // fills (view_dispatcher.c:276), and starting an application parks this thread
    FuriMessageQueue* queue;

    ViewHolder* view_holder;
    FileBrowser* browser;
    Submenu* recent;
    LoaderRecent* history;
} LoaderApplicationsApp;

static bool loader_applications_item_callback(
    FuriString* path,
    void* context,
    uint8_t** icon_ptr,
    FuriString* item_name) {
    LoaderApplicationsApp* loader_applications_app = context;
    furi_assert(loader_applications_app);
    return flipper_application_load_name_and_icon(
        path, loader_applications_app->storage, icon_ptr, item_name);
}

// A queued path is the application to start, NULL is Back on the root of the list.
// Runs on the GUI thread, so it must not wait for the queue: dropping a press costs
// the user another one, holding up the GUI thread costs everyone
static void loader_applications_queue_path(LoaderApplicationsApp* app, FuriString* path) {
    if(furi_message_queue_put(app->queue, &path, 0) != FuriStatusOk) {
        FURI_LOG_W(TAG, "Queue full, press dropped");
        if(path) furi_string_free(path);
    }
}

static void loader_applications_browser_callback(void* context) {
    LoaderApplicationsApp* app = context;
    // Copied on the thread that writes it: the next press rewrites selected_path,
    // and it can land while the application this one asks for is still starting
    loader_applications_queue_path(app, furi_string_alloc_set(app->selected_path));
}

static void loader_applications_back_callback(void* context) {
    LoaderApplicationsApp* app = context;
    loader_applications_queue_path(app, NULL);
}

static void loader_applications_recent_callback(void* context, uint32_t index) {
    LoaderApplicationsApp* app = context;
    loader_applications_queue_path(app, furi_string_alloc_set(app->history->entries + index));
}

static const char* loader_applications_recent_name(
    LoaderApplicationsApp* app,
    const char* key,
    FuriString* title) {
    if(key[0] == '/') {
        if(!storage_file_exists(app->storage, key)) return NULL;
        path_extract_filename_no_ext(strrchr(key, '/') + 1, title);
        return furi_string_get_cstr(title);
    }
    for(size_t i = 0; i < FLIPPER_APPS_COUNT; ++i) {
        if(strcmp(key, FLIPPER_APPS[i].appid) == 0) return FLIPPER_APPS[i].name;
    }
    return NULL;
}

static void loader_applications_recent_refresh(LoaderApplicationsApp* app) {
    free(app->history);
    app->history = loader_recent_load(app->storage);
    submenu_reset(app->recent);
    submenu_set_header(app->recent, "Recent");
    FuriString* title = furi_string_alloc();
    bool any = false;
    for(size_t i = 0; i < app->history->size; i += strlen(app->history->entries + i) + 1) {
        const char* name = loader_applications_recent_name(app, app->history->entries + i, title);
        if(name) {
            submenu_add_item(app->recent, name, i, loader_applications_recent_callback, app);
            any = true;
        }
    }
    if(!any) submenu_add_item(app->recent, "No recent apps", 0, NULL, NULL);
    furi_string_free(title);
}

static LoaderApplicationsApp* loader_applications_app_alloc(const char* mode) {
    LoaderApplicationsApp* app = calloc(1, sizeof(LoaderApplicationsApp));
    app->storage = furi_record_open(RECORD_STORAGE);
    app->loader = furi_record_open(RECORD_LOADER);
    app->queue = furi_message_queue_alloc(PATH_QUEUE_SIZE, sizeof(FuriString*));
    Gui* gui = furi_record_open(RECORD_GUI);
    app->view_holder = view_holder_alloc();
    view_holder_attach_to_gui(app->view_holder, gui);
    view_holder_set_back_callback(app->view_holder, loader_applications_back_callback, app);

    View* view;
    if(mode && strcmp(mode, LOADER_RECENT_NAME) == 0) {
        app->recent = submenu_alloc();
        loader_applications_recent_refresh(app);
        view = submenu_get_view(app->recent);
    } else {
        app->selected_path = furi_string_alloc_set(APPS_PATH);
        FuriString* root = furi_string_alloc_set(APPS_PATH);
        if(mode) furi_string_cat_printf(root, "/%s", mode);
        app->browser = file_browser_alloc(app->selected_path);
        file_browser_configure(
            app->browser, ".fap|.js", APPS_PATH, true, false, &I_unknown_10px, true);
        file_browser_set_app_mode(
            app->browser, mode != NULL, mode && strcmp(mode, "Sub-GHz") == 0 ? "Sub-GHz" : NULL);
        file_browser_set_callback(app->browser, loader_applications_browser_callback, app);
        file_browser_set_item_callback(app->browser, loader_applications_item_callback, app);
        file_browser_start(app->browser, root);
        furi_string_free(root);
        view = file_browser_get_view(app->browser);
    }
    view_holder_set_view(app->view_holder, view);
    return app;
}

static void loader_applications_app_free(LoaderApplicationsApp* app) {
    furi_assert(app);

    view_holder_set_view(app->view_holder, NULL);
    if(app->browser) {
        file_browser_stop(app->browser);
        file_browser_free(app->browser);
        furi_string_free(app->selected_path);
    } else {
        submenu_free(app->recent);
        free(app->history);
    }
    view_holder_free(app->view_holder);
    furi_record_close(RECORD_GUI);

    // A press still queued owns its path
    FuriString* path;
    while(furi_message_queue_get(app->queue, &path, 0) == FuriStatusOk) {
        if(path) furi_string_free(path);
    }
    furi_message_queue_free(app->queue);
    furi_record_close(RECORD_LOADER);
    furi_record_close(RECORD_STORAGE);
    free(app);
}

#define APPLICATION_STOP_EVENT 1

static void loader_pubsub_callback(const void* message, void* context) {
    const LoaderEvent* event = message;
    const FuriThreadId thread_id = (FuriThreadId)context;

    if(event->type == LoaderEventTypeNoMoreAppsInQueue) {
        furi_thread_flags_set(thread_id, APPLICATION_STOP_EVENT);
    }
}

static void
    loader_applications_start_app(LoaderApplicationsApp* app, const char* name, const char* args) {
    dolphin_deed(DolphinDeedPluginStart);

    // load app
    FuriThreadId thread_id = furi_thread_get_current_id();
    FuriPubSubSubscription* subscription =
        furi_pubsub_subscribe(loader_get_pubsub(app->loader), loader_pubsub_callback, thread_id);

    LoaderStatus status = loader_start_with_gui_error(app->loader, name, args);

    if(status == LoaderStatusOk) {
        furi_thread_flags_wait(APPLICATION_STOP_EVENT, FuriFlagWaitAny, FuriWaitForever);
    }

    furi_pubsub_unsubscribe(loader_get_pubsub(app->loader), subscription);
    furi_thread_flags_clear(APPLICATION_STOP_EVENT);
}

static int32_t loader_applications_thread(void* p) {
    LoaderApplications* loader_applications = p;
#ifdef APP_ARCHIVE
    if(loader_applications->mode && strcmp(loader_applications->mode, "Archive") == 0) {
        archive_app(ARCHIVE_START_BROWSER);
    } else
#endif
    {
        LoaderApplicationsApp* app = loader_applications_app_alloc(loader_applications->mode);

        FuriString* path;
        while(true) {
            furi_check(furi_message_queue_get(app->queue, &path, FuriWaitForever) == FuriStatusOk);
            if(!path) break;

            if(furi_string_end_withi(path, ".js")) {
                loader_applications_start_app(app, LOADER_JS_RUNNER, furi_string_get_cstr(path));
            } else {
                loader_applications_start_app(app, furi_string_get_cstr(path), NULL);
            }
            furi_string_free(path);
            if(app->recent) {
                view_holder_set_view(app->view_holder, NULL);
                loader_applications_recent_refresh(app);
                view_holder_set_view(app->view_holder, submenu_get_view(app->recent));
            }
        }

        loader_applications_app_free(app);
    }

    if(loader_applications->closed_cb) {
        loader_applications->closed_cb(loader_applications->context);
    }

    return 0;
}
