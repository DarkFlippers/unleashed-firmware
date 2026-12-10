#pragma once

#include "mf_classic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MfClassicListener MfClassicListener;

typedef enum {
    MfClassicListenerEventTypeAuthContextPartCollected,
    MfClassicListenerEventTypeAuthContextFullCollected,
    /** PartCollected for a nested auth: its nt goes out encrypted, so a reader whose key differs
     * from the dump's answers another nt and MFKey32 cannot use the attempt */
    MfClassicListenerEventTypeAuthContextNestedPartCollected,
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
