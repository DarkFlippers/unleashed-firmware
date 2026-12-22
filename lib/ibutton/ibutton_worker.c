#include "ibutton_worker_i.h"
#include "ibutton_protocols.h"

#include <core/check.h>
#include <toolbox/api_lock.h>

typedef enum {
    iButtonMessageEnd,
    iButtonMessageStop,
    iButtonMessageRead,
    iButtonMessageWriteId,
    iButtonMessageWriteCopy,
    iButtonMessageEmulate,
    iButtonMessageNotifyEmulate,
} iButtonMessageType;

typedef struct {
    iButtonMessageType type;
    union {
        iButtonKey* key;
        FuriApiLock lock; /**< Stop only: unlocked once idle, NULL if nobody waits */
    } data;
} iButtonMessage;

static int32_t ibutton_worker_thread(void* thread_context);

iButtonWorker* ibutton_worker_alloc(iButtonProtocols* protocols) {
    furi_check(protocols);

    iButtonWorker* worker = malloc(sizeof(iButtonWorker));

    worker->protocols = protocols;
    worker->messages = furi_message_queue_alloc(1, sizeof(iButtonMessage));

    worker->mode_index = iButtonWorkerModeIdle;
    // Honouring the user's setting is opt-in, see ibutton_worker_set_write_targets().
    worker->write_target_mask = ibutton_write_targets_default();
    worker->write_target = iButtonWriteTargetMax;
    worker->thread = furi_thread_alloc_ex("iButtonWorker", 2048, ibutton_worker_thread, worker);

    return worker;
}

void ibutton_worker_set_write_targets(iButtonWorker* worker, iButtonWriteTargetMask mask) {
    furi_check(worker);

    worker->write_target_mask = mask & IBUTTON_WRITE_TARGET_MASK_ALL;
}

const char* ibutton_worker_get_write_chip_name(iButtonWorker* worker) {
    furi_check(worker);

    if(worker->write_target >= iButtonWriteTargetMax) return "";

    return ibutton_write_target_name(worker->write_target);
}

void ibutton_worker_read_set_callback(
    iButtonWorker* worker,
    iButtonWorkerReadCallback callback,
    void* context) {
    furi_check(worker);
    furi_check(worker->mode_index == iButtonWorkerModeIdle);

    worker->read_cb = callback;
    worker->cb_ctx = context;
}

void ibutton_worker_write_set_callback(
    iButtonWorker* worker,
    iButtonWorkerWriteCallback callback,
    void* context) {
    furi_check(worker);
    furi_check(worker->mode_index == iButtonWorkerModeIdle);

    worker->write_cb = callback;
    worker->cb_ctx = context;
}

void ibutton_worker_emulate_set_callback(
    iButtonWorker* worker,
    iButtonWorkerEmulateCallback callback,
    void* context) {
    furi_check(worker);
    furi_check(worker->mode_index == iButtonWorkerModeIdle);

    worker->emulate_cb = callback;
    worker->cb_ctx = context;
}

void ibutton_worker_read_start(iButtonWorker* worker, iButtonKey* key) {
    furi_check(worker);

    iButtonMessage message = {.type = iButtonMessageRead, .data.key = key};

    furi_check(
        furi_message_queue_put(worker->messages, &message, FuriWaitForever) == FuriStatusOk);
}

void ibutton_worker_write_id_start(iButtonWorker* worker, iButtonKey* key) {
    furi_check(worker);
    furi_check(key);

    // Refused before the worker starts, not in the tick: letting the attempt fail would be
    // reported as "no blank detected", indistinguishable from an empty reader.
    if(!ibutton_protocols_is_writable(worker->protocols, key)) {
        ibutton_worker_write_report(worker, iButtonWorkerWriteCannotWrite);
        return;
    }

    iButtonMessage message = {.type = iButtonMessageWriteId, .data.key = key};

    furi_check(
        furi_message_queue_put(worker->messages, &message, FuriWaitForever) == FuriStatusOk);
}

void ibutton_worker_write_copy_start(iButtonWorker* worker, iButtonKey* key) {
    furi_check(worker);
    furi_check(key);

    iButtonMessage message = {.type = iButtonMessageWriteCopy, .data.key = key};

    furi_check(
        furi_message_queue_put(worker->messages, &message, FuriWaitForever) == FuriStatusOk);
}

void ibutton_worker_emulate_start(iButtonWorker* worker, iButtonKey* key) {
    furi_check(worker);

    iButtonMessage message = {.type = iButtonMessageEmulate, .data.key = key};

    furi_check(
        furi_message_queue_put(worker->messages, &message, FuriWaitForever) == FuriStatusOk);
}

void ibutton_worker_stop(iButtonWorker* worker) {
    furi_check(worker);

    // The caller goes on to reset, load or free the key, so it must not get there while the worker
    // still uses it. A callback, on the worker's own thread, cannot wait for itself.
    const bool wait = furi_thread_get_state(worker->thread) != FuriThreadStateStopped &&
                      furi_thread_get_current_id() != furi_thread_get_id(worker->thread);

    iButtonMessage message = {
        .type = iButtonMessageStop,
        .data.lock = wait ? api_lock_alloc_locked() : NULL,
    };

    furi_check(
        furi_message_queue_put(worker->messages, &message, FuriWaitForever) == FuriStatusOk);

    if(message.data.lock) {
        api_lock_wait_unlock_and_free(message.data.lock);
    }
}

void ibutton_worker_free(iButtonWorker* worker) {
    furi_check(worker);

    furi_message_queue_free(worker->messages);
    furi_thread_free(worker->thread);

    free(worker);
}

void ibutton_worker_start_thread(iButtonWorker* worker) {
    furi_check(worker);

    furi_thread_start(worker->thread);
}

void ibutton_worker_stop_thread(iButtonWorker* worker) {
    furi_check(worker);

    iButtonMessage message = {.type = iButtonMessageEnd};

    furi_check(
        furi_message_queue_put(worker->messages, &message, FuriWaitForever) == FuriStatusOk);

    furi_thread_join(worker->thread);
}

void ibutton_worker_switch_mode(iButtonWorker* worker, iButtonWorkerMode mode) {
    ibutton_worker_modes[worker->mode_index].stop(worker);
    worker->mode_index = mode;
    worker->wait = ibutton_worker_modes[mode].quant;
    ibutton_worker_modes[worker->mode_index].start(worker);
}

void ibutton_worker_notify_emulate(iButtonWorker* worker) {
    iButtonMessage message = {.type = iButtonMessageNotifyEmulate};
    // we're running in an interrupt context, so we can't wait
    // and we can drop message if queue is full, that's ok for that message
    furi_message_queue_put(worker->messages, &message, 0);
}

void ibutton_worker_set_key_p(iButtonWorker* worker, iButtonKey* key) {
    worker->key = key;
}

static int32_t ibutton_worker_thread(void* thread_context) {
    iButtonWorker* worker = thread_context;
    bool running = true;
    iButtonMessage message;
    FuriStatus status;

    worker->wait = ibutton_worker_modes[worker->mode_index].quant;
    ibutton_worker_modes[worker->mode_index].start(worker);

    while(running) {
        const iButtonWorkerModeType* mode = &ibutton_worker_modes[worker->mode_index];
        status = furi_message_queue_get(worker->messages, &message, worker->wait);
        if(status == FuriStatusOk) {
            switch(message.type) {
            case iButtonMessageEnd:
                ibutton_worker_switch_mode(worker, iButtonWorkerModeIdle);
                ibutton_worker_set_key_p(worker, NULL);
                running = false;
                break;
            case iButtonMessageStop:
                ibutton_worker_switch_mode(worker, iButtonWorkerModeIdle);
                ibutton_worker_set_key_p(worker, NULL);
                if(message.data.lock) api_lock_unlock(message.data.lock);
                break;
            case iButtonMessageRead:
                ibutton_worker_set_key_p(worker, message.data.key);
                ibutton_worker_switch_mode(worker, iButtonWorkerModeRead);
                break;
            case iButtonMessageWriteId:
                ibutton_worker_set_key_p(worker, message.data.key);
                ibutton_worker_switch_mode(worker, iButtonWorkerModeWriteId);
                break;
            case iButtonMessageWriteCopy:
                ibutton_worker_set_key_p(worker, message.data.key);
                ibutton_worker_switch_mode(worker, iButtonWorkerModeWriteCopy);
                break;
            case iButtonMessageEmulate:
                ibutton_worker_set_key_p(worker, message.data.key);
                ibutton_worker_switch_mode(worker, iButtonWorkerModeEmulate);
                break;
            case iButtonMessageNotifyEmulate:
                if(worker->emulate_cb) {
                    worker->emulate_cb(worker->cb_ctx, true);
                }
                break;
            }
        } else if(status == FuriStatusErrorTimeout) {
            // Before the tick, which may switch the mode
            worker->wait = mode->quant;
            mode->tick(worker);
        } else {
            furi_crash("iButton worker error");
        }
    }

    ibutton_worker_modes[worker->mode_index].stop(worker);

    return 0;
}
