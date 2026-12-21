#include "ibutton_key_i.h"
#include "ibutton_protocols_i.h"

#include <furi.h>

#include <string.h>

struct iButtonKey {
    iButtonProtocolId protocol_id;
    iButtonProtocolData* protocol_data;
    size_t protocol_data_size;
};

iButtonKey* ibutton_key_alloc(size_t data_size) {
    iButtonKey* key = malloc(sizeof(iButtonKey));

    // Not used: apps pass less than the protocol they then set needs, too
    UNUSED(data_size);

    key->protocol_id = iButtonProtocolIdInvalid;

    return key;
}

void ibutton_key_free(iButtonKey* key) {
    furi_check(key);

    free(key->protocol_data);
    free(key);
}

void ibutton_key_reset(iButtonKey* key) {
    furi_check(key);

    key->protocol_id = iButtonProtocolIdInvalid;

    free(key->protocol_data);
    key->protocol_data = NULL;
    key->protocol_data_size = 0;
}

iButtonProtocolId ibutton_key_get_protocol_id(const iButtonKey* key) {
    furi_check(key);

    return key->protocol_id;
}

void ibutton_key_set_protocol_id(iButtonKey* key, iButtonProtocolId protocol_id) {
    furi_check(key);

    if(protocol_id != iButtonProtocolIdInvalid) {
        const size_t data_size = ibutton_protocols_get_data_size(protocol_id);

        // Not resized while it fits exactly: a pointer into the data outlives setting the same id
        if(data_size != key->protocol_data_size) {
            // Keeps what both sizes hold, and zeroes what it adds: realloc() copies the old block
            // rounded up, with whatever its tail holds
            key->protocol_data = realloc(key->protocol_data, data_size); //-V701
            if(data_size > key->protocol_data_size) {
                memset(
                    (uint8_t*)key->protocol_data + key->protocol_data_size,
                    0,
                    data_size - key->protocol_data_size);
            }
            key->protocol_data_size = data_size;
        }
    }

    key->protocol_id = protocol_id;
}

iButtonProtocolData* ibutton_key_get_protocol_data(const iButtonKey* key) {
    return key->protocol_data;
}

size_t ibutton_key_get_protocol_data_size(const iButtonKey* key) {
    return key->protocol_data_size;
}
