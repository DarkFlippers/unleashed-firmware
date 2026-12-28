#include "archive_files.h"
#include "archive_apps.h"
#include "archive_browser.h"

#define TAG "Archive"

#define ASSETS_DIR "assets"

void archive_set_file_type(ArchiveFile_t* file, const char* path, bool is_folder, bool is_app) {
    furi_assert(file);

    file->is_app = is_app;
    if(is_app) {
        file->type = archive_get_app_filetype(archive_get_app_type(path));
    } else {
        for(size_t i = 0; i < COUNT_OF(known_ext); i++) {
            if((known_ext[i][0] == '?') || (known_ext[i][0] == '*')) continue;
            if(furi_string_end_withi(file->path, known_ext[i])) {
                if((i == ArchiveFileTypeBadUsb) || (i == ArchiveFileTypeSubGhzRemote)) {
                    if((furi_string_search(file->path, EXT_PATH("badusb")) == 0) ||
                       (furi_string_search(file->path, ANY_PATH("badusb")) == 0)) {
                        file->type = ArchiveFileTypeBadUsb;
                        return; // *.txt file is a BadUSB script only if it is in BadUSB folder
                    }
                    if((furi_string_search(file->path, EXT_PATH("subghz_remote")) == 0) ||
                       (furi_string_search(file->path, ANY_PATH("subghz_remote")) == 0)) {
                        file->type = ArchiveFileTypeSubGhzRemote;
                        return; // *.txt file is a SubRem map file only if it is in SubRem folder
                    }
                } else {
                    file->type = i;
                    return;
                }
            }
        }

        if(is_folder) {
            file->type = ArchiveFileTypeFolder;
        } else {
            // Zeroed: path_extract_extension leaves the buffer untouched for a dotless name
            char tmp_extension[MAX_EXT_LEN] = {0};
            path_extract_extension(file->path, tmp_extension, MAX_EXT_LEN);
            if((strcmp(tmp_extension, ".txt") == 0) || (strcmp(tmp_extension, ".md") == 0)) {
                file->is_text_file = true;
            }
            file->type = ArchiveFileTypeUnknown;
        }
    }
}

bool archive_get_items(void* context, const char* path) {
    furi_assert(context);

    bool res = false;
    ArchiveBrowserView* browser = context;

    if(archive_get_tab(browser) == ArchiveTabFavorites) {
        res = archive_favorites_read(browser);
    } else if(strncmp(path, "/app:", 5) == 0) {
        res = archive_app_read_dir(browser, path);
    }
    return res;
}

void archive_file_append(const char* path, const char* format, ...) {
    furi_assert(path);

    FuriString* string;
    va_list args;
    va_start(args, format);
    string = furi_string_alloc_vprintf(format, args);
    va_end(args);

    Storage* fs_api = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(fs_api);

    bool res = storage_file_open(file, path, FSAM_WRITE, FSOM_OPEN_APPEND);

    if(res) {
        storage_file_write(file, furi_string_get_cstr(string), furi_string_size(string));
    }

    furi_string_free(string);
    storage_file_close(file);
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
}

bool archive_delete_file(void* context, const char* format, ...) {
    furi_assert(context);

    FuriString* filename;
    va_list args;
    va_start(args, format);
    filename = furi_string_alloc_vprintf(format, args);
    va_end(args);

    ArchiveBrowserView* browser = context;
    Storage* fs_api = furi_record_open(RECORD_STORAGE);

    FileInfo fileinfo;
    const bool is_dir =
        (storage_common_stat(fs_api, furi_string_get_cstr(filename), &fileinfo) == FSE_OK) &&
        file_info_is_dir(&fileinfo);

    bool res = false;

    if(is_dir) {
        res = storage_simply_remove_recursive(fs_api, furi_string_get_cstr(filename));
    } else {
        res = (storage_common_remove(fs_api, furi_string_get_cstr(filename)) == FSE_OK);
    }

    furi_record_close(RECORD_STORAGE);

    if(res) {
        if(archive_is_favorite("%s", furi_string_get_cstr(filename))) {
            archive_favorites_delete("%s", furi_string_get_cstr(filename));
        }
        archive_file_array_rm_selected(browser);
    }

    furi_string_free(filename);
    return res;
}

FS_Error archive_rename_copy_file_or_dir(
    void* context,
    const char* src_path,
    const char* dst_path,
    bool copy) {
    furi_assert(context);

    FURI_LOG_I(TAG, "%s from %s to %s", copy ? "Copy" : "Rename/Move", src_path, dst_path);

    Storage* fs_api = furi_record_open(RECORD_STORAGE);

    FuriString* temp_str = furi_string_alloc_set(dst_path);

    FS_Error error = FSE_OK;

    if(!path_contains_only_ascii(dst_path)) {
        error = FSE_INVALID_NAME;
    } else if(!copy && !strcmp(src_path, dst_path)) {
        error = FSE_EXIST;
    } else if(!copy && storage_common_equivalent_path(fs_api, src_path, dst_path)) {
        // Same entry under a different spelling, as when only the case of the name changes:
        // the free-name search below would see the entry itself as a collision and rename to
        // a numbered name instead, so the rename goes straight to storage.
        error = storage_common_rename(fs_api, src_path, dst_path);
    } else {
        if(storage_common_exists(fs_api, dst_path)) {
            FuriString* filename = furi_string_alloc();
            char* file_ext = malloc(MAX_EXT_LEN + 1);
            strncpy(file_ext, "", MAX_EXT_LEN);

            path_extract_filename(temp_str, filename, true);
            path_extract_extension(temp_str, file_ext, MAX_EXT_LEN);

            path_extract_dirname(dst_path, temp_str);

            storage_get_next_filename(
                fs_api,
                furi_string_get_cstr(temp_str),
                furi_string_get_cstr(filename),
                file_ext,
                filename,
                255);

            furi_string_cat_printf(temp_str, "/%s%s", furi_string_get_cstr(filename), file_ext);

            dst_path = furi_string_get_cstr(temp_str);

            furi_string_free(filename);
            free(file_ext);
        }

        if(copy) {
            error = storage_common_copy(fs_api, src_path, dst_path);
        } else {
            error = storage_common_rename(fs_api, src_path, dst_path);
        }
    }
    furi_record_close(RECORD_STORAGE);

    if(error == FSE_OK && !copy && archive_is_favorite("%s", src_path)) {
        archive_favorites_rename(src_path, dst_path);
    }

    if(error == FSE_OK) {
        FURI_LOG_I(
            TAG, "%s from %s to %s is DONE", copy ? "Copy" : "Rename/Move", src_path, dst_path);
    } else {
        FURI_LOG_E(
            TAG,
            "%s failed: %s, Code: %d",
            copy ? "Copy" : "Rename/Move",
            filesystem_api_error_get_desc(error),
            error);
    }

    furi_string_free(temp_str);

    return error;
}
