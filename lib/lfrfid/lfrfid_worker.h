/** @file lfrfid_worker.h
 * 
 * LFRFID worker
 */

#pragma once
#include <toolbox/protocols/protocol_dict.h>
#include "protocols/lfrfid_protocols.h"
#include "lfrfid_write_targets.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LFRFIDWorkerWriteOK,
    LFRFIDWorkerWriteProtocolCannotBeWritten,
    LFRFIDWorkerWriteFobCannotBeWritten,
    LFRFIDWorkerWriteTooLongToWrite,
    LFRFIDWorkerWriteStartTarget, // a new write target/variant attempt started (progress UI)
    LFRFIDWorkerWriteNoEnabledTarget, // the chips that could write it are disabled in settings
    // Write-and-set-password only.
    LFRFIDWorkerWriteCannotRead, // a tag is there, but not one whose blocks can be read back
    LFRFIDWorkerWriteAlreadyProtected, // it has a password already, so writing needs that one
    LFRFIDWorkerWriteKeyNotStored, // a data block would not take the key; nothing was protected
    LFRFIDWorkerWritePasswordNotStored, // block 7 would not take it, so nothing was protected
    LFRFIDWorkerWriteProtectionRefused, // block 7 holds it, but block 0 refused to turn it on
    LFRFIDWorkerWriteProtectionUnchecked, // block 7 holds it, block 0 was written, not confirmed
} LFRFIDWorkerWriteResult;

typedef enum {
    LFRFIDWorkerReadTypeAuto,
    LFRFIDWorkerReadTypeASKOnly,
    LFRFIDWorkerReadTypePSKOnly,
    LFRFIDWorkerReadTypeASK134, // ASK only, 134.2kHz carrier (FDX-A/B native frequency)
} LFRFIDWorkerReadType;

typedef enum {
    LFRFIDWorkerReadSenseStart, // TODO FL-3516: not implemented
    LFRFIDWorkerReadSenseEnd, // TODO FL-3516: not implemented
    LFRFIDWorkerReadSenseCardStart,
    LFRFIDWorkerReadSenseCardEnd,
    LFRFIDWorkerReadStartASK,
    LFRFIDWorkerReadStartPSK,
    LFRFIDWorkerReadDone,
    LFRFIDWorkerReadStartASK134,
} LFRFIDWorkerReadResult;

typedef enum {
    LFRFIDWorkerReadRawFileError,
    LFRFIDWorkerReadRawOverrun,
} LFRFIDWorkerReadRawResult;

typedef enum {
    LFRFIDWorkerEmulateRawFileError,
    LFRFIDWorkerEmulateRawOverrun,
} LFRFIDWorkerEmulateRawResult;

typedef void (
    *LFRFIDWorkerReadCallback)(LFRFIDWorkerReadResult result, ProtocolId protocol, void* context);
typedef void (*LFRFIDWorkerWriteCallback)(LFRFIDWorkerWriteResult result, void* context);

typedef void (*LFRFIDWorkerReadRawCallback)(LFRFIDWorkerReadRawResult result, void* context);
typedef void (*LFRFIDWorkerEmulateRawCallback)(LFRFIDWorkerEmulateRawResult result, void* context);

typedef struct LFRFIDWorker LFRFIDWorker;

/** Allocate LF-RFID worker
 * @return LFRFIDWorker* 
 */
LFRFIDWorker* lfrfid_worker_alloc(ProtocolDict* dict);

/** Free LF-RFID worker
 *
 * @param      worker  The worker
 */
void lfrfid_worker_free(LFRFIDWorker* worker);

/** Start LF-RFID worker thread
 *
 * @param      worker  The worker
 */
void lfrfid_worker_start_thread(LFRFIDWorker* worker);

/** Stop LF-RFID worker thread and the running mode, wait until both ended
 *
 * @param      worker  The worker
 */
void lfrfid_worker_stop_thread(LFRFIDWorker* worker);

/** Start read mode
 *
 * @param      worker    The worker
 * @param      type      The type
 * @param      callback  The callback
 * @param      context   The context
 */
void lfrfid_worker_read_start(
    LFRFIDWorker* worker,
    LFRFIDWorkerReadType type,
    LFRFIDWorkerReadCallback callback,
    void* context);

/** Restrict which chips write mode is allowed to try
 *
 * Applies to lfrfid_worker_write_start() only - lfrfid_worker_write_and_set_pass_start()
 * addresses a T5577 by definition. A worker starts at lfrfid_write_targets_default(), so a
 * caller that never calls this tries every target the protocol supports except the opt-in ones.
 *
 * @param      worker  The worker
 * @param      mask    Mask of LFRFIDWriteTarget bits, see lfrfid_write_targets_default()
 */
void lfrfid_worker_set_write_targets(LFRFIDWorker* worker, LFRFIDWriteTargetMask mask);

/** Set the password a write-and-set-password run will store
 *
 * Applies to lfrfid_worker_write_and_set_pass_start() only. This is the word to store in block
 * 7, not a password to address frames with - that mode sends none - so a worker left at zero
 * would protect a tag with zero rather than leave it open.
 *
 * @param      worker    The worker
 * @param      password  The password to write into block 7
 */
void lfrfid_worker_set_password(LFRFIDWorker* worker, uint32_t password);

/** Start write mode
 *
 * @param      worker    The worker
 * @param      protocol  The protocol
 * @param      callback  The callback
 * @param      context   The context
 */
void lfrfid_worker_write_start(
    LFRFIDWorker* worker,
    LFRFIDProtocol protocol,
    LFRFIDWorkerWriteCallback callback,
    void* context);

/**
 * @brief Start write and set pass mode
 * 
 * @param worker 
 * @param protocol 
 * @param callback 
 * @param context 
 */
void lfrfid_worker_write_and_set_pass_start(
    LFRFIDWorker* worker,
    LFRFIDProtocol protocol,
    LFRFIDWorkerWriteCallback callback,
    void* context);

/**
 * Start emulate mode
 * @param worker 
 */
void lfrfid_worker_emulate_start(LFRFIDWorker* worker, LFRFIDProtocol protocol);

/** Start raw read mode
 *
 * @param      worker    The worker
 * @param      filename  The filename
 * @param      type      The type
 * @param      callback  The callback
 * @param      context   The context
 */
void lfrfid_worker_read_raw_start(
    LFRFIDWorker* worker,
    const char* filename,
    LFRFIDWorkerReadType type,
    LFRFIDWorkerReadRawCallback callback,
    void* context);

/** Emulate raw read mode
 *
 * @param      worker    The worker
 * @param      filename  The filename
 * @param      callback  The callback
 * @param      context   The context
 */
void lfrfid_worker_emulate_raw_start(
    LFRFIDWorker* worker,
    const char* filename,
    LFRFIDWorkerEmulateRawCallback callback,
    void* context);

/** Stop all modes
 *
 * @param      worker  The worker
 */
void lfrfid_worker_stop(LFRFIDWorker* worker);

/** Name of the chip the last successful write landed on
 *
 * Set by the write modes when a write is verified (e.g. "T5577", "EM4305" or a
 * Hitag micro model code like "8210"). Returns an empty string when nothing has
 * been written yet or the chip could not be identified.
 *
 * @param      worker  The worker
 * @return     pointer to a NUL-terminated, worker-owned string (single line, no newline)
 */
const char* lfrfid_worker_get_write_chip_name(LFRFIDWorker* worker);

#ifdef __cplusplus
}
#endif
