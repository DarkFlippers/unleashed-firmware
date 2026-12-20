#pragma once

typedef enum {
    // Reserve first 100 events for button types and indexes, starting from 0
    iButtonCustomEventReserved = 100,

    iButtonCustomEventBack,
    iButtonCustomEventTextEditResult,
    iButtonCustomEventByteEditChanged,
    iButtonCustomEventByteEditResult,
    iButtonCustomEventWorkerEmulated,
    iButtonCustomEventWorkerRead,
    iButtonCustomEventWorkerWriteOK,
    iButtonCustomEventWorkerWriteSameKey,
    iButtonCustomEventWorkerWriteNoDetect,
    iButtonCustomEventWorkerWriteCannotWrite,
    iButtonCustomEventWorkerWriteStartTarget,
    iButtonCustomEventWorkerWriteNoEnabledTarget,

    iButtonCustomEventTm01xErased,
    iButtonCustomEventTm01xNotLocked,
    iButtonCustomEventTm01xEraseFailed,

    iButtonCustomEventRpcLoadFile,
    iButtonCustomEventRpcExit,
    iButtonCustomEventRpcSessionClose,
} iButtonCustomEvent;
