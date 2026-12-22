/**
 * @file ibutton_key.h
 * 
 * iButton key data holder
 */

#pragma once

#include <core/string.h>

#include "protocols/protocol_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct iButtonKey iButtonKey;

/**
 * Allocate a key object
 *
 * The key takes as much memory as its protocol needs once it has one, whatever data_size is.
 * @param [in] data_size ibutton_protocols_get_max_data_size(), which older firmware relies on
 * @return pointer to the key object
 */
iButtonKey* ibutton_key_alloc(size_t data_size);

/**
 * Destroy the key object, free resources
 * @param [in] key pointer to the key object
 */
void ibutton_key_free(iButtonKey* key);

/**
 * Get the protocol id held by the key
 * @param [in] key pointer to the key object
 * @return protocol id held by the key
 */
iButtonProtocolId ibutton_key_get_protocol_id(const iButtonKey* key);

/**
 * Set the protocol id held by the key
 *
 * Data got from ibutton_protocols_get_editable_data() is no longer valid if the id changes, nor
 * after the key is reset, read or loaded.
 * @param [in] key pointer to the key object
 * @param [in] protocol_id new protocol id
 */
void ibutton_key_set_protocol_id(iButtonKey* key, iButtonProtocolId protocol_id);

/**
 * Reset the protocol id and free the data held by the key
 * @param [in] key pointer to the key object
 */
void ibutton_key_reset(iButtonKey* key);

#ifdef __cplusplus
}
#endif
