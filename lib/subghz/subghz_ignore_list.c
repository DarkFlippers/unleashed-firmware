#include "subghz_ignore_list_i.h"

#include "subghz_protocol_registry.h"

#include <furi.h>
#include <storage/storage.h>
#include <toolbox/stream/buffered_file_stream.h>

// One flag per protocol, by its index in the registry
struct SubGhzIgnoreList {
    size_t count;
    bool ignored[];
};

SubGhzIgnoreList* subghz_ignore_list_alloc_from(const char* path) {
    const size_t count = subghz_protocol_registry_count(&subghz_protocol_registry);
    SubGhzIgnoreList* instance = malloc(sizeof(SubGhzIgnoreList) + count);
    instance->count = count;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    Stream* stream = buffered_file_stream_alloc(storage);
    FuriString* line = furi_string_alloc();

    if(buffered_file_stream_open(stream, path, FSAM_READ, FSOM_OPEN_EXISTING)) {
        while(stream_read_line(stream, line)) {
            furi_string_trim(line);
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

SubGhzIgnoreList* subghz_ignore_list_alloc(void) {
    return subghz_ignore_list_alloc_from(SUBGHZ_IGNORE_LIST_PATH);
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
