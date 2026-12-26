#include "loader_recent.h"
#include <toolbox/crc32_calc.h>

#define RECENT_A      EXT_PATH("apps_data/loader/recent-v1.a")
#define RECENT_B      EXT_PATH("apps_data/loader/recent-v1.b")
#define RECENT_HEADER offsetof(LoaderRecent, entries)

static uint32_t loader_recent_crc(const LoaderRecent* history) {
    uint32_t crc = crc32_calc_buffer(0, &history->revision, sizeof(history->revision));
    crc = crc32_calc_buffer(crc, &history->size, sizeof(history->size));
    return crc32_calc_buffer(crc, history->entries, history->size);
}

typedef struct {
    uint32_t revision, crc, size;
} RecentHeader;

_Static_assert(sizeof(RecentHeader) == RECENT_HEADER, "Recent header layout changed");

static bool loader_recent_open_slot(File* file, unsigned slot, RecentHeader* header) {
    return storage_file_open(file, slot ? RECENT_B : RECENT_A, FSAM_READ, FSOM_OPEN_EXISTING) &&
           storage_file_read(file, header, sizeof(*header)) == sizeof(*header) &&
           (header->revision & 1) == slot && header->size &&
           header->size <= LOADER_RECENT_CAPACITY;
}

static bool
    loader_recent_read_body(File* file, const RecentHeader* header, LoaderRecent* history) {
    memcpy(history, header, sizeof(*header));
    if(storage_file_read(file, history->entries, history->size) != history->size ||
       history->entries[history->size - 1] || loader_recent_crc(history) != history->crc) {
        return false;
    }
    unsigned count = 0;
    for(size_t i = 0; i < history->size;) {
        size_t bytes = strlen(history->entries + i) + 1;
        if(bytes < 2 || bytes > LOADER_RECENT_KEY_MAX || ++count > LOADER_RECENT_COUNT)
            return false;
        i += bytes;
    }
    return true;
}

// Read both tiny headers, then the payload of the newest candidate. The same
// buffer can be reused for recovery, so we never hold two payloads in RAM.
static LoaderRecent* loader_recent_read_latest(
    Storage* storage, File* file, size_t reserve, bool* io_ok) {
    File* slots[] = {file, storage_file_alloc(storage)};
    RecentHeader headers[2];
    bool a = loader_recent_open_slot(slots[0], 0, &headers[0]);
    bool b = loader_recent_open_slot(slots[1], 1, &headers[1]);
    bool valid[] = {a, b};
    size_t size_a = a ? headers[0].size : 0;
    size_t size_b = b ? headers[1].size : 0;
    // Reserve room for promotion without retaining a full-size buffer for short paths.
    size_t capacity = (size_a > size_b ? size_a : size_b) + reserve;
    if(capacity > LOADER_RECENT_CAPACITY) capacity = LOADER_RECENT_CAPACITY;
    LoaderRecent* history = malloc(sizeof(LoaderRecent) + capacity);
    unsigned first = b && (!a || (int32_t)(headers[1].revision - headers[0].revision) > 0);
    unsigned second = first ^ 1;
    if(!(valid[first] && loader_recent_read_body(slots[first], &headers[first], history)) &&
       !(valid[second] && loader_recent_read_body(slots[second], &headers[second], history))) {
        history->revision = 0;
        history->size = 0;
    }

    *io_ok = true;
    for(unsigned i = 0; i < 2; i++) {
        FS_Error error = storage_file_get_error(slots[i]);
        if(error != FSE_OK && error != FSE_NOT_EXIST) *io_ok = false;
        storage_file_close(slots[i]);
    }
    storage_file_free(slots[1]);
    // Never overwrite a record that might just be temporarily unreadable.
    return history;
}

LoaderRecent* loader_recent_load(Storage* storage) {
    if(storage_sd_status(storage) != FSE_OK) return calloc(1, sizeof(LoaderRecent));
    File* file = storage_file_alloc(storage);
    bool io_ok;
    LoaderRecent* history = loader_recent_read_latest(storage, file, 0, &io_ok);
    storage_file_free(file);
    return history;
}

static bool loader_recent_promote(LoaderRecent* history, const char* key) {
    size_t length = strlen(key) + 1;
    size_t prefix = history->size;
    size_t new_size = prefix + length;
    unsigned count = 0;
    for(size_t pos = 0; pos < history->size; pos += strlen(history->entries + pos) + 1) {
        if(strcasecmp(history->entries + pos, key) == 0) {
            if(!pos) return false;
            // Case-insensitive equality implies the same byte count. Rotate only
            // the prefix; the suffix is already at its final offset.
            prefix = pos;
            new_size = history->size;
            break;
        }
        if(++count == LOADER_RECENT_COUNT) {
            prefix = pos;
            new_size = pos + length;
        }
    }
    memmove(history->entries + length, history->entries, prefix);
    memcpy(history->entries, key, length);
    history->size = new_size;
    ++history->revision;
    history->crc = loader_recent_crc(history);
    return true;
}

void loader_recent_record(Storage* storage, const char* key) {
    size_t bytes = strlen(key) + 1;
    if(bytes < 2 || bytes > LOADER_RECENT_KEY_MAX || storage_sd_status(storage) != FSE_OK) return;

    File* file = storage_file_alloc(storage);
    bool io_ok;
    LoaderRecent* history = loader_recent_read_latest(storage, file, bytes, &io_ok);
    if(io_ok && loader_recent_promote(history, key)) {
        const char* path = (history->revision & 1) ? RECENT_B : RECENT_A;
        bool open = storage_file_open(file, path, FSAM_WRITE, FSOM_OPEN_ALWAYS);
        if(!open) {
            FS_Error error = storage_file_get_error(file);
            storage_file_close(file);
            if(error == FSE_NOT_EXIST) {
                storage_common_mkdir(storage, EXT_PATH("apps_data"));
                storage_common_mkdir(storage, EXT_PATH("apps_data/loader"));
                open = storage_file_open(file, path, FSAM_WRITE, FSOM_OPEN_ALWAYS);
            }
        }
        if(open) {
            size_t bytes = RECENT_HEADER + history->size;
            // Leave any old padding in place. Readers check only the declared payload.
            // OPEN_ALWAYS sets the FatFs cursor to 0.
            if(storage_file_write(file, history, bytes) != bytes || !storage_file_sync(file))
                FURI_LOG_W("LoaderRecent", "Cannot save recent history");
        }
        storage_file_close(file);
    }
    free(history);
    storage_file_free(file);
}
