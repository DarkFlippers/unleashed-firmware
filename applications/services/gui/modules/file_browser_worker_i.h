#pragma once

#include "file_browser_worker.h"

// Internal APIs used only by FileBrowser inside the firmware binary

#ifdef __cplusplus
extern "C" {
#endif

const char* file_browser_worker_get_path_current(BrowserWorker* browser);

#ifdef __cplusplus
}
#endif

BrowserWorker* file_browser_worker_alloc_paused(
    FuriString* path,
    const char* base_path,
    const char* ext_filter,
    bool skip_assets,
    bool hide_dot_files,
    bool confined);
void file_browser_worker_start(BrowserWorker* browser);
void file_browser_worker_folder_up(BrowserWorker* browser, size_t levels);
