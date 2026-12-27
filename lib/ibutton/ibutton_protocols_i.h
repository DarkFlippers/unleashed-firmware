#pragma once

#include "ibutton_protocols.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Bytes a key of this protocol holds. */
size_t ibutton_protocols_get_data_size(iButtonProtocolId id);

#ifdef __cplusplus
}
#endif
