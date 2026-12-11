#pragma once

#include "mf_classic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MfClassicListener MfClassicListener;

typedef enum {
    MfClassicListenerEventTypeAuthContextPartCollected,
    MfClassicListenerEventTypeAuthContextFullCollected,
    /** The reader's key failed a plain auth: nt went out in the clear, so MFKey32 can use it */
    MfClassicListenerEventTypeAuthFailed,
    /** The reader's key failed a nested auth. Its nt reached the reader encrypted under the dump's
     * key for that sector, so the reader answered another nt and MFKey32 cannot use it */
    MfClassicListenerEventTypeNestedAuthFailed,
} MfClassicListenerEventType;

typedef union {
    MfClassicAuthContext auth_context;
} MfClassicListenerEventData;

typedef struct {
    MfClassicListenerEventType type;
    MfClassicListenerEventData* data;
} MfClassicListenerEvent;

#ifdef __cplusplus
}
#endif
