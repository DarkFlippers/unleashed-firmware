/** @file ibutton_write_targets_i.h
 *
 * Trying the write targets on the blank on the reader, internal definitions
 */

#pragma once

#include "ibutton_write_targets.h"

#include "protocols/blanks/blank.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Targets that can carry a key of this type. */
iButtonWriteTargetMask ibutton_write_targets_for_key_type(iButtonBlankKeyType type);

/** Target a write attempt tries at the given step. Not the enum order, which saved masks pin.
 *
 * @param      index  Step, below iButtonWriteTargetMax
 */
iButtonWriteTarget ibutton_write_target_by_order(size_t index);

typedef struct {
    iButtonBlankKeyType type;
    /** In the form iButtonBlankKeyType gives */
    const uint8_t* data;
    /** Targets the key's protocol allows, each with a writer for type */
    iButtonWriteTargetMask targets;
    /** Listen for the blank sending the key's code. Needed if a target is confirm_by_code. May
     * leave the pin in any state. */
    bool (*hears_code)(void* context);
    void* context;
} iButtonWriteTargetRequest;

/** Try each target that both request and write_ctx allow, until one is written and verified.
 *
 * Starts and stops the bus. Call it with the scheduler running.
 *
 * @return     true if a blank holds the key
 */
bool ibutton_write_targets_write(
    OneWireHost* host,
    const iButtonWriteTargetRequest* request,
    const iButtonWriteTargetContext* write_ctx);

#ifdef __cplusplus
}
#endif
