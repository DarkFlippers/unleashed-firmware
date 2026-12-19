#pragma once

#include <storage/storage.h>

#define LOADER_JS_RUNNER      EXT_PATH("apps/assets/js_app.fap")
#define LOADER_RECENT_COUNT   10u
#define LOADER_RECENT_KEY_MAX 280u

// Packed file: revision, CRC32, byte length, then NUL-terminated launch identifiers.
// A leaf may be a firmware appid or an absolute SD path. No application arguments are stored.
#define LOADER_RECENT_CAPACITY (LOADER_RECENT_COUNT * LOADER_RECENT_KEY_MAX)

typedef struct {
    uint32_t revision;
    uint32_t crc;
    uint32_t size;
    char entries[];
} LoaderRecent;

LoaderRecent* loader_recent_load(Storage* storage);
void loader_recent_record(Storage* storage, const char* key);
