#include "subghz_ignore_list.h"

#include "subghz_protocol_registry.h"

#include <furi.h>
#include <storage/storage.h>
#include <toolbox/stream/file_stream.h>

// One flag per protocol, by its index in the registry. Bytes, so that a write from one thread
// never touches a neighbour another thread is reading
struct SubGhzIgnoreList {
    size_t count;
    bool ignored[];
};

SubGhzIgnoreList* subghz_ignore_list_alloc(void) {
    const size_t count = subghz_protocol_registry_count(&subghz_protocol_registry);
    SubGhzIgnoreList* instance = malloc(sizeof(SubGhzIgnoreList) + count);
    instance->count = count;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    Stream* stream = file_stream_alloc(storage);
    FuriString* line = furi_string_alloc();

    if(file_stream_open(stream, SUBGHZ_IGNORE_LIST_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        while(stream_read_line(stream, line)) {
            furi_string_trim(line, " \n");
            subghz_ignore_list_set(
                instance,
                subghz_protocol_registry_get_by_name(
                    &subghz_protocol_registry, furi_string_get_cstr(line)),
                true);
        }
    }

    furi_string_free(line);
    stream_free(stream);
    furi_record_close(RECORD_STORAGE);

    return instance;
}

void subghz_ignore_list_free(SubGhzIgnoreList* instance) {
    furi_check(instance);
    free(instance);
}

static size_t
    subghz_ignore_list_find(const SubGhzIgnoreList* instance, const SubGhzProtocol* protocol) {
    furi_check(instance);
    size_t i = 0;
    while((i < instance->count) && (subghz_protocol_registry.items[i] != protocol)) {
        i++;
    }
    return i;
}

bool subghz_ignore_list_get(const SubGhzIgnoreList* instance, const SubGhzProtocol* protocol) {
    const size_t i = subghz_ignore_list_find(instance, protocol);
    return (i < instance->count) && instance->ignored[i];
}

void subghz_ignore_list_set(
    SubGhzIgnoreList* instance,
    const SubGhzProtocol* protocol,
    bool ignored) {
    const size_t i = subghz_ignore_list_find(instance, protocol);
    if(i < instance->count) instance->ignored[i] = ignored;
}

bool subghz_ignore_list_is_empty(const SubGhzIgnoreList* instance) {
    furi_check(instance);
    return memchr(instance->ignored, true, instance->count) == NULL;
}
