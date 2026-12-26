#include "file_browser_worker.h"
#include "file_browser_worker_i.h"
#include "file_breadcrumb_i.h"

#include <storage/filesystem_api_defines.h>
#include <storage/storage.h>

#include <toolbox/path.h>
#include <core/check.h>
#include <core/common_defines.h>
#include <furi.h>

#include <m-array.h>
#include <stdbool.h>
#include <stddef.h>

#define TAG "BrowserWorker"

#define ASSETS_DIR          "assets"
#define BROWSER_ROOT        STORAGE_EXT_PATH_PREFIX
#define FILE_NAME_LEN_MAX   256
#define LONG_LOAD_THRESHOLD 100

typedef enum {
    WorkerEvtStop = (1 << 0),
    WorkerEvtLoad = (1 << 1),
    WorkerEvtFolderEnter = (1 << 2),
    WorkerEvtFolderExit = (1 << 3),
    WorkerEvtFolderRefresh = (1 << 4),
    WorkerEvtConfigChange = (1 << 5),
} WorkerEvtFlags;

#define WORKER_FLAGS_ALL                                                          \
    (WorkerEvtStop | WorkerEvtLoad | WorkerEvtFolderEnter | WorkerEvtFolderExit | \
     WorkerEvtFolderRefresh | WorkerEvtConfigChange)

ARRAY_DEF(IdxLastArray, int32_t) //-V658
ARRAY_DEF(ExtFilterArray, FuriString*, FURI_STRING_OPLIST) //-V658

struct BrowserWorker {
    FuriThread* thread;

    FuriString* path_start;
    FuriString* path_current;
    FuriString* path_next;
    int32_t item_sel_idx;
    size_t parent_levels;
    uint32_t load_offset;
    uint32_t load_count;
    bool skip_assets;
    bool confined;
    bool hide_dot_files;
    IdxLastArray_t idx_last;
    ExtFilterArray_t ext_filter;

    void* cb_ctx;
    BrowserWorkerFolderOpenCallback folder_cb;
    BrowserWorkerFolderErrorCallback folder_error_cb;
    BrowserWorkerListLoadCallback list_load_cb;
    BrowserWorkerListItemCallback list_item_cb;
    BrowserWorkerLongLoadCallback long_load_cb;
};

static bool browser_path_is_file(FuriString* path) {
    bool state = false;
    FileInfo file_info;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    if(storage_common_stat(storage, furi_string_get_cstr(path), &file_info) == FSE_OK) {
        if(!file_info_is_dir(&file_info)) {
            state = true;
        }
    }
    furi_record_close(RECORD_STORAGE);
    return state;
}

static bool browser_path_trim(FuriString* path) {
    bool is_root = false;
    size_t filename_start = furi_string_search_rchar(path, '/');
    furi_string_left(path, filename_start);
    if((furi_string_empty(path)) || (filename_start == FURI_STRING_FAILURE)) {
        furi_string_set(path, BROWSER_ROOT);
        is_root = true;
    }
    return is_root;
}
static void browser_parse_ext_filter(ExtFilterArray_t ext_filter, const char* filter_str) {
    ExtFilterArray_reset(ext_filter);
    if(!filter_str) {
        return;
    }

    size_t len = strlen(filter_str);
    if(len == 0) {
        return;
    }

    size_t str_offset = 0;
    FuriString* ext_temp = furi_string_alloc();
    while(1) {
        size_t ext_len = strcspn(&filter_str[str_offset], "|");

        furi_string_set_strn(ext_temp, &filter_str[str_offset], ext_len);
        ExtFilterArray_push_back(ext_filter, ext_temp);

        str_offset += ext_len + 1;
        if(str_offset >= len) {
            break;
        }
    }
    furi_string_free(ext_temp);
}

static bool browser_filter_by_name(BrowserWorker* browser, FuriString* name, bool is_folder) {
    // Skip dot files if enabled
    if(browser->hide_dot_files) {
        if(furi_string_start_with_str(name, ".")) {
            return false;
        }
    }

    if(is_folder) {
        // Skip assets folders (if enabled)
        if(browser->skip_assets) {
            return (furi_string_cmp_str(name, ASSETS_DIR) == 0) ? (false) : (true);
        } else {
            return true;
        }
    } else {
        // Filter files by extension
        if(ExtFilterArray_size(browser->ext_filter) == 0) {
            return true;
        }

        ExtFilterArray_it_t it;
        for(ExtFilterArray_it(it, browser->ext_filter); !ExtFilterArray_end_p(it);
            ExtFilterArray_next(it)) {
            FuriString* ext = *ExtFilterArray_cref(it);
            if((furi_string_empty(ext)) || (furi_string_cmp_str(ext, "*") == 0)) {
                return true;
            }
            if(furi_string_end_withi(name, ext)) {
                return true;
            }
        }
    }
    return false;
}

static bool browser_folder_check_and_switch(BrowserWorker* browser, FuriString* path) {
    FileInfo file_info;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    bool is_root = false;

    if(furi_string_search_rchar(path, '/') == 0) {
        is_root = true;
    }

    // A start path naming a file is normal and trims silently; a stat that fails is not
    bool reported = false;

    while(1) {
        // Check if folder is existing and navigate back if not
        FS_Error error = storage_common_stat(storage, furi_string_get_cstr(path), &file_info);
        if(error == FSE_OK) {
            if(file_info_is_dir(&file_info)) {
                break;
            }
        } else if(!reported) {
            // Once per navigation, naming the path that failed, not every ancestor tried
            reported = true;
            FURI_LOG_W(
                TAG,
                "Cannot stat %s: %s, going back",
                furi_string_get_cstr(path),
                storage_error_get_desc(error));
        }
        if(is_root || (browser->confined && furi_string_equal(path, browser->path_start))) {
            break;
        }
        is_root = browser_path_trim(path);
    }

    furi_record_close(RECORD_STORAGE);
    return is_root || (browser->confined && furi_string_equal(path, browser->path_start));
}

static void browser_log_error(File* directory, FuriString* path, const char* what) {
    FURI_LOG_E(
        TAG,
        "Cannot %s %s: %s",
        what,
        furi_string_get_cstr(path),
        storage_file_get_error_desc(directory));
}

// A read stops the same way on the last entry as on a failure: FSE_NOT_EXIST is the end
// of the folder, any other error means the rest of it was never seen
static bool browser_dir_read_complete(File* directory) {
    FS_Error error = storage_file_get_error(directory);
    return (error == FSE_OK) || (error == FSE_NOT_EXIST);
}

static bool browser_folder_init(
    BrowserWorker* browser,
    FuriString* path,
    FuriString* filename,
    uint32_t* item_cnt,
    int32_t* file_idx) {
    bool state = false;
    FileInfo file_info;
    uint32_t total_files_cnt = 0;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* directory = storage_file_alloc(storage);

    char name_temp[FILE_NAME_LEN_MAX];
    FuriString* name_str;
    name_str = furi_string_alloc();

    *item_cnt = 0;
    *file_idx = -1;

    do {
        if(!storage_dir_open(directory, furi_string_get_cstr(path))) {
            // Some release packs omit optional category directories (for example Media).
            state = browser->confined && furi_string_equal(path, browser->path_start) &&
                    storage_file_get_error(directory) == FSE_NOT_EXIST;
            if(!state) browser_log_error(directory, path, "open");
            break;
        }
        state = true;
        while(1) {
            if(!storage_dir_read(directory, &file_info, name_temp, FILE_NAME_LEN_MAX)) {
                break;
            }
            if((storage_file_get_error(directory) == FSE_OK) && (name_temp[0] != '\0')) {
                total_files_cnt++;
                furi_string_set(name_str, name_temp);
                if(browser_filter_by_name(browser, name_str, file_info_is_dir(&file_info))) {
                    if(!furi_string_empty(filename)) {
                        if(furi_string_cmp(name_str, filename) == 0) {
                            *file_idx = *item_cnt;
                        }
                    }
                    (*item_cnt)++;
                }
                if(total_files_cnt == LONG_LOAD_THRESHOLD) {
                    // There are too many files in folder and counting them will take some time - send callback to app
                    if(browser->long_load_cb) {
                        browser->long_load_cb(browser->cb_ctx);
                    }
                }
            }
        }
        if(!browser_dir_read_complete(directory)) {
            // A count short of the folder would hide the entries past it for good
            browser_log_error(directory, path, "count");
            state = false;
        }
    } while(0);

    furi_string_free(name_str);

    storage_dir_close(directory);
    storage_file_free(directory);

    furi_record_close(RECORD_STORAGE);

    return state;
}

static void browser_folder_report(
    BrowserWorker* browser,
    uint32_t item_cnt,
    int32_t file_idx,
    bool is_root,
    bool opened) {
    if(browser->folder_cb) {
        browser->folder_cb(browser->cb_ctx, item_cnt, file_idx, is_root);
    }
    // folder_cb resets the view for the folder, clearing the error, so report after it
    if(!opened && browser->folder_error_cb) {
        browser->folder_error_cb(browser->cb_ctx);
    }
}

// Every load ends with a last item, so the view stops waiting on it. After an abort there
// are no further items, which is also true when the read died part way through
static void browser_load_aborted(BrowserWorker* browser, uint32_t offset) {
    if(browser->list_load_cb) {
        browser->list_load_cb(browser->cb_ctx, offset);
    }
    if(browser->list_item_cb) {
        browser->list_item_cb(browser->cb_ctx, NULL, 0, false, true);
    }
}

// The folder is gone, so the view loses the rows it was promised and gets the error.
// Offset 0, because an unreadable folder has nothing left to show but the back item
static void browser_load_failed(
    BrowserWorker* browser,
    File* directory,
    FuriString* path,
    const char* what) {
    browser_log_error(directory, path, what);
    browser_load_aborted(browser, 0);
    if(browser->folder_error_cb) {
        browser->folder_error_cb(browser->cb_ctx);
    }
}

// Load files list by chunks, like it was originally, not compatible with sorting, sorting needs to be disabled to use this
static bool browser_folder_load_chunked(
    BrowserWorker* browser,
    FuriString* path,
    uint32_t offset,
    uint32_t count) {
    FileInfo file_info;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* directory = storage_file_alloc(storage);

    char name_temp[FILE_NAME_LEN_MAX];
    FuriString* name_str;
    name_str = furi_string_alloc();

    uint32_t items_cnt = 0;

    do {
        if(!storage_dir_open(directory, furi_string_get_cstr(path))) {
            browser_load_failed(browser, directory, path, "open for loading");
            break;
        }

        items_cnt = 0;
        while(items_cnt < offset) {
            if(!storage_dir_read(directory, &file_info, name_temp, FILE_NAME_LEN_MAX)) {
                break;
            }
            if(storage_file_get_error(directory) == FSE_OK) {
                furi_string_set(name_str, name_temp);
                if(browser_filter_by_name(browser, name_str, file_info_is_dir(&file_info))) {
                    items_cnt++;
                }
            } else {
                break;
            }
        }
        if(items_cnt != offset) {
            if(browser_dir_read_complete(directory)) {
                // Nothing is wrong with the folder, it just lost entries under us
                FURI_LOG_W(
                    TAG,
                    "Folder shrank below offset %lu while loading: %s",
                    offset,
                    furi_string_get_cstr(path));
                browser_load_aborted(browser, offset);
            } else {
                browser_load_failed(browser, directory, path, "seek in");
            }
            break;
        }

        if(browser->list_load_cb) {
            browser->list_load_cb(browser->cb_ctx, offset);
        }

        items_cnt = 0;
        while(items_cnt < count) {
            if(!storage_dir_read(directory, &file_info, name_temp, FILE_NAME_LEN_MAX)) {
                break;
            }
            if(storage_file_get_error(directory) == FSE_OK) {
                furi_string_set(name_str, name_temp);
                if(browser_filter_by_name(browser, name_str, file_info_is_dir(&file_info))) {
                    furi_string_printf(name_str, "%s/%s", furi_string_get_cstr(path), name_temp);
                    if(browser->list_item_cb) {
                        browser->list_item_cb(
                            browser->cb_ctx,
                            name_str,
                            items_cnt,
                            file_info_is_dir(&file_info),
                            false);
                    }
                    items_cnt++;
                }
            } else {
                break;
            }
        }
        if(browser->list_item_cb) {
            browser->list_item_cb(browser->cb_ctx, NULL, 0, false, true);
        }
        if(!browser_dir_read_complete(directory)) {
            browser_load_failed(browser, directory, path, "load");
        }
    } while(0);

    furi_string_free(name_str);

    storage_dir_close(directory);
    storage_file_free(directory);

    furi_record_close(RECORD_STORAGE);

    return items_cnt == count;
}

// Load all files at once, may cause memory overflow so need to limit that to about 400 files
static bool browser_folder_load_full(BrowserWorker* browser, FuriString* path) {
    FileInfo file_info;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* directory = storage_file_alloc(storage);

    char name_temp[FILE_NAME_LEN_MAX];
    FuriString* name_str;
    name_str = furi_string_alloc();

    uint32_t items_cnt = 0;

    bool ret = false;
    do {
        if(!storage_dir_open(directory, furi_string_get_cstr(path))) {
            browser_load_failed(browser, directory, path, "open for loading");
            break;
        }
        if(browser->list_load_cb) {
            browser->list_load_cb(browser->cb_ctx, 0);
        }
        while(storage_dir_read(directory, &file_info, name_temp, FILE_NAME_LEN_MAX) &&
              storage_file_get_error(directory) == FSE_OK) {
            furi_string_set(name_str, name_temp);
            if(browser_filter_by_name(browser, name_str, file_info_is_dir(&file_info))) {
                furi_string_printf(name_str, "%s/%s", furi_string_get_cstr(path), name_temp);
                if(browser->list_item_cb) {
                    browser->list_item_cb(
                        browser->cb_ctx, name_str, items_cnt, file_info_is_dir(&file_info), false);
                }
                items_cnt++;
            }
        }
        if(browser->list_item_cb) {
            browser->list_item_cb(browser->cb_ctx, NULL, 0, false, true);
        }
        if(!browser_dir_read_complete(directory)) {
            browser_load_failed(browser, directory, path, "load");
            break;
        }
        ret = true;
    } while(0);

    furi_string_free(name_str);

    storage_dir_close(directory);
    storage_file_free(directory);

    furi_record_close(RECORD_STORAGE);

    return ret;
}

static int32_t browser_worker(void* context) {
    BrowserWorker* browser = (BrowserWorker*)context;
    furi_check(browser);
    FURI_LOG_D(TAG, "Start");

    uint32_t items_cnt = 0;
    // Carried beside items_cnt: the count it holds is only as good as the folder it came from
    bool folder_ok = true;
    FuriString* path;
    path = furi_string_alloc_set(BROWSER_ROOT);
    browser->item_sel_idx = -1;

    FuriString* filename;
    filename = furi_string_alloc();

    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtConfigChange);

    while(1) {
        uint32_t flags =
            furi_thread_flags_wait(WORKER_FLAGS_ALL, FuriFlagWaitAny, FuriWaitForever);
        furi_check((flags & FuriFlagError) == 0);

        if(flags & WorkerEvtConfigChange) {
            // If start path is a path to the file - try finding index of this file in a folder
            if(browser_path_is_file(browser->path_next)) {
                path_extract_filename(browser->path_next, filename, false);
            }
            IdxLastArray_reset(browser->idx_last);

            furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtFolderEnter);
        }

        if(flags & WorkerEvtFolderEnter) {
            furi_string_set(path, browser->path_next);
            bool is_root = browser_folder_check_and_switch(browser, path);

            // Push previous selected item index to history array
            IdxLastArray_push_back(browser->idx_last, browser->item_sel_idx);

            int32_t file_idx = 0;
            bool opened = browser_folder_init(browser, path, filename, &items_cnt, &file_idx);
            furi_string_set(browser->path_current, path);
            FURI_LOG_D(
                TAG,
                "Enter folder: %s items: %lu idx: %ld",
                furi_string_get_cstr(path),
                items_cnt,
                file_idx);
            folder_ok = opened;
            browser_folder_report(browser, items_cnt, file_idx, is_root, opened);
            furi_string_reset(filename);
        }

        if(flags & WorkerEvtFolderExit) {
            size_t levels = browser->parent_levels;
            const bool archive_jump = levels != 0;
            size_t target_len = 0;
            if(archive_jump) {
                target_len = file_breadcrumb_parent_offset(furi_string_get_cstr(path), NULL, &levels);
                furi_string_left(path, target_len);
            } else {
                // The standard file picker keeps its original single-step navigation.
                browser_path_trim(path);
            }
            bool is_root = browser_folder_check_and_switch(browser, path);
            int32_t file_idx = 0;
            bool opened = browser_folder_init(browser, path, filename, &items_cnt, &file_idx);
            if(archive_jump) {
                if(furi_string_size(path) == target_len) {
                    while(levels-- && IdxLastArray_size(browser->idx_last)) {
                        IdxLastArray_pop_back(&file_idx, browser->idx_last);
                    }
                    if(file_idx < 0 || (uint32_t)file_idx >= items_cnt) file_idx = 0;
                } else {
                    IdxLastArray_reset(browser->idx_last);
                }
            } else if(IdxLastArray_size(browser->idx_last)) {
                IdxLastArray_pop_back(&file_idx, browser->idx_last);
            }
            furi_string_set(browser->path_current, path);
            FURI_LOG_D(
                TAG,
                "Exit to: %s items: %lu idx: %ld",
                furi_string_get_cstr(path),
                items_cnt,
                file_idx);
            folder_ok = opened;
            browser_folder_report(browser, items_cnt, file_idx, is_root, opened);
        }

        if(flags & WorkerEvtFolderRefresh) {
            bool is_root = browser_folder_check_and_switch(browser, path);

            int32_t file_idx = 0;
            furi_string_reset(filename);
            bool opened = browser_folder_init(browser, path, filename, &items_cnt, &file_idx);
            FURI_LOG_D(
                TAG,
                "Refresh folder: %s items: %lu idx: %ld",
                furi_string_get_cstr(path),
                items_cnt,
                browser->item_sel_idx);
            folder_ok = opened;
            browser_folder_report(browser, items_cnt, browser->item_sel_idx, is_root, opened);
        }

        if(flags & WorkerEvtLoad) {
            FURI_LOG_D(
                TAG, "Load offset: %lu cnt: %lu", browser->load_offset, browser->load_count);
            if(!folder_ok || (browser->confined && !items_cnt)) {
                // Still emit the synthetic row; an empty category needs no second disk scan.
                browser_load_aborted(browser, 0);
            } else if(items_cnt > BROWSER_SORT_THRESHOLD) {
                browser_folder_load_chunked(
                    browser, path, browser->load_offset, browser->load_count);
            } else {
                browser_folder_load_full(browser, path);
            }
        }

        if(flags & WorkerEvtStop) {
            break;
        }
    }

    furi_string_free(filename);
    furi_string_free(path);

    FURI_LOG_D(TAG, "End");
    return 0;
}

BrowserWorker* file_browser_worker_alloc_paused(
    FuriString* path,
    const char* base_path,
    const char* ext_filter,
    bool skip_assets,
    bool hide_dot_files,
    bool confined) {
    BrowserWorker* browser = malloc(sizeof(BrowserWorker));

    IdxLastArray_init(browser->idx_last);
    ExtFilterArray_init(browser->ext_filter);

    browser_parse_ext_filter(browser->ext_filter, ext_filter);
    browser->skip_assets = skip_assets;
    browser->hide_dot_files = hide_dot_files;
    browser->confined = confined;

    browser->path_current = furi_string_alloc_set(path);
    browser->path_next = furi_string_alloc_set(path);

    browser->path_start = furi_string_alloc();
    if(base_path) {
        furi_string_set_str(browser->path_start, base_path);
    }

    browser->thread = furi_thread_alloc_ex("BrowserWorker", 2048, browser_worker, browser);
    return browser;
} //-V773

void file_browser_worker_start(BrowserWorker* browser) {
    furi_thread_start(browser->thread);
}

BrowserWorker* file_browser_worker_alloc(
    FuriString* path,
    const char* base_path,
    const char* ext_filter,
    bool skip_assets,
    bool hide_dot_files) {
    BrowserWorker* browser = file_browser_worker_alloc_paused(
        path, base_path, ext_filter, skip_assets, hide_dot_files, false);
    file_browser_worker_start(browser);
    return browser;
}

void file_browser_worker_free(BrowserWorker* browser) {
    furi_check(browser);

    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtStop);
    furi_thread_join(browser->thread);
    furi_thread_free(browser->thread);

    furi_string_free(browser->path_next);
    furi_string_free(browser->path_current);
    furi_string_free(browser->path_start);

    IdxLastArray_clear(browser->idx_last);
    ExtFilterArray_clear(browser->ext_filter);

    free(browser);
}

void file_browser_worker_set_callback_context(BrowserWorker* browser, void* context) {
    furi_check(browser);
    browser->cb_ctx = context;
}

void file_browser_worker_set_folder_callback(
    BrowserWorker* browser,
    BrowserWorkerFolderOpenCallback cb) {
    furi_check(browser);
    browser->folder_cb = cb;
}

void file_browser_worker_set_folder_error_callback(
    BrowserWorker* browser,
    BrowserWorkerFolderErrorCallback cb) {
    furi_check(browser);
    browser->folder_error_cb = cb;
}

void file_browser_worker_set_list_callback(
    BrowserWorker* browser,
    BrowserWorkerListLoadCallback cb) {
    furi_check(browser);
    browser->list_load_cb = cb;
}

void file_browser_worker_set_item_callback(
    BrowserWorker* browser,
    BrowserWorkerListItemCallback cb) {
    furi_check(browser);
    browser->list_item_cb = cb;
}

void file_browser_worker_set_long_load_callback(
    BrowserWorker* browser,
    BrowserWorkerLongLoadCallback cb) {
    furi_check(browser);
    browser->long_load_cb = cb;
}

void file_browser_worker_set_config(
    BrowserWorker* browser,
    FuriString* path,
    const char* ext_filter,
    bool skip_assets,
    bool hide_dot_files) {
    furi_check(browser);
    furi_string_set(browser->path_next, path);
    browser_parse_ext_filter(browser->ext_filter, ext_filter);
    browser->skip_assets = skip_assets;
    browser->hide_dot_files = hide_dot_files;
    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtConfigChange);
}

const char* file_browser_worker_get_path_current(BrowserWorker* browser) {
    furi_check(browser);
    return furi_string_get_cstr(browser->path_current);
}

void file_browser_worker_folder_enter(BrowserWorker* browser, FuriString* path, int32_t item_idx) {
    furi_check(browser);
    furi_string_set(browser->path_next, path);
    browser->item_sel_idx = item_idx;
    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtFolderEnter);
}

bool file_browser_worker_is_in_start_folder(BrowserWorker* browser) {
    furi_check(browser);
    return furi_string_cmp(browser->path_start, browser->path_current) == 0;
}

void file_browser_worker_folder_exit(BrowserWorker* browser) {
    furi_check(browser);
    browser->parent_levels = 0;
    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtFolderExit);
}

void file_browser_worker_folder_up(BrowserWorker* browser, size_t levels) {
    furi_check(browser && levels);
    browser->parent_levels = levels;
    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtFolderExit);
}

void file_browser_worker_folder_refresh(BrowserWorker* browser, int32_t item_idx) {
    furi_check(browser);
    browser->item_sel_idx = item_idx;
    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtFolderRefresh);
}

void file_browser_worker_load(BrowserWorker* browser, uint32_t offset, uint32_t count) {
    furi_check(browser);
    browser->load_offset = offset;
    browser->load_count = count;
    furi_thread_flags_set(furi_thread_get_id(browser->thread), WorkerEvtLoad);
}
