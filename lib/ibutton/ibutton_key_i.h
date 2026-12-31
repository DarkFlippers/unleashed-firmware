#pragma once

#include "ibutton_key.h"

#include "protocols/protocol_common_i.h"

#ifdef __cplusplus
extern "C" {
#endif

/** NULL until the key has been given a protocol. Setting another protocol may move it. */
iButtonProtocolData* ibutton_key_get_protocol_data(const iButtonKey* key);

size_t ibutton_key_get_protocol_data_size(const iButtonKey* key);

#ifdef __cplusplus
}
#endif
