#pragma once

#include "mf_classic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MfClassicListener MfClassicListener;

typedef enum {
    MfClassicListenerEventTypeAuthContextPartCollected,
    MfClassicListenerEventTypeAuthContextFullCollected,
    /** The reader's key failed a plain auth. A failed nested auth is not reported: its nt reached
     * the reader encrypted under the dump's key, so the reader answered another nt */
    MfClassicListenerEventTypeAuthFailed,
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
