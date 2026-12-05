#pragma once

#include <storage/storage.h>
#include <strings.h>

#define LOADER_APPS_PATH            EXT_PATH("apps")
#define LOADER_APPS_CATEGORY_PREFIX LOADER_APPS_PATH "/"

static inline bool loader_apps_category_name_valid(const char* name) {
    return name && name[0] && name[0] != '.' && strcasecmp(name, "assets") != 0 &&
           !strpbrk(name, "/\\:");
}

static inline bool loader_apps_category_path_valid(const char* path) {
    const size_t prefix_len = sizeof(LOADER_APPS_CATEGORY_PREFIX) - 1;
    return path && strncmp(path, LOADER_APPS_CATEGORY_PREFIX, prefix_len) == 0 &&
           loader_apps_category_name_valid(path + prefix_len);
}
