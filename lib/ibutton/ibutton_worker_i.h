/**
 * @file ibutton_worker_i.h
 * 
 * iButton worker, internal definitions 
 */

#pragma once

#include <core/thread.h>
#include <core/message_queue.h>

#include "ibutton_worker.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint32_t first_quant; /**< Wait before the first tick, ms */
    const uint32_t quant; /**< Wait before each later one, ms */
    void (*const start)(iButtonWorker* worker);
    void (*const tick)(iButtonWorker* worker);
    void (*const stop)(iButtonWorker* worker);
} iButtonWorkerModeType;

typedef enum {
    iButtonWorkerModeIdle,
    iButtonWorkerModeRead,
    iButtonWorkerModeWriteId,
    iButtonWorkerModeWriteCopy,
    iButtonWorkerModeEmulate,
} iButtonWorkerMode;

struct iButtonWorker {
    iButtonKey* key;
    iButtonProtocols* protocols;
    iButtonWorkerMode mode_index;
    bool ticked; /**< Since the mode was entered */
    FuriMessageQueue* messages;
    FuriThread* thread;

    iButtonWorkerReadCallback read_cb;
    iButtonWorkerWriteCallback write_cb;
    iButtonWorkerEmulateCallback emulate_cb;

    iButtonWriteTargetMask write_target_mask;
    // iButtonWriteTargetMax until a target is attempted; the name is derived, not copied.
    iButtonWriteTarget write_target;

    void* cb_ctx;
};

extern const iButtonWorkerModeType ibutton_worker_modes[];

void ibutton_worker_switch_mode(iButtonWorker* worker, iButtonWorkerMode mode);
void ibutton_worker_notify_emulate(iButtonWorker* worker);

/** Hand a write result to the callback, if one is set. */
void ibutton_worker_write_report(iButtonWorker* worker, iButtonWorkerWriteResult result);

#ifdef __cplusplus
}
#endif
