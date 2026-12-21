/** @file ibutton_write_targets.h
 *
 * Blank chip types a key can be written onto.
 *
 * A Dallas key carries no hint of which blank is in front of the reader, so a write attempt
 * tries each enabled target in ibutton_write_target_by_order() order and keeps the one whose
 * read-back matches; a blank that identifies itself ends the pass. A target is what
 * the user enables or disables in settings, and the enum value is the bit position in the saved
 * mask - so append new ones at the end, and see ibutton_settings.c for what that means for an
 * existing settings file.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <one_wire/one_wire_host.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    iButtonWriteTargetRW1990_1,
    iButtonWriteTargetRW1990_2,
    iButtonWriteTargetTM2004,
    iButtonWriteTargetTM01x,
    iButtonWriteTargetArcticBear,
    iButtonWriteTargetRW057CM,

    iButtonWriteTargetMax,
} iButtonWriteTarget;

/** A set of write targets, one bit per iButtonWriteTarget. */
typedef uint32_t iButtonWriteTargetMask;

/** Every target. Use it to validate a mask, not to build one - see ibutton_write_targets_default(). */
#define IBUTTON_WRITE_TARGET_MASK_ALL \
    ((iButtonWriteTargetMask)((1UL << iButtonWriteTargetMax) - 1))

/** Bit this target occupies in a mask. */
#define IBUTTON_WRITE_TARGET_BIT(target) ((iButtonWriteTargetMask)(1UL << (target)))

/** Targets enabled when the user has expressed no preference.
 *
 * @return     mask of iButtonWriteTarget bits
 */
iButtonWriteTargetMask ibutton_write_targets_default(void);

/** Human readable name, for the write screen and the settings list.
 *
 * @param      target  The write target
 * @return     a static string, never NULL
 */
const char* ibutton_write_target_name(iButtonWriteTarget target);

/** Target a write attempt tries at the given step. Not the enum order, which saved masks pin.
 *
 * @param      index  Step, below iButtonWriteTargetMax
 * @return     the target tried at that step
 */
iButtonWriteTarget ibutton_write_target_by_order(size_t index);

/** What a blank type can tell about the blank on the reader before writing it. */
typedef enum {
    iButtonWriteTargetDetectionAbsent, /**< Not this type: skip it */
    iButtonWriteTargetDetectionUnknown, /**< The type has no way to tell: write and read back */
    iButtonWriteTargetDetectionIdentified, /**< This type: no other type's writer applies */
} iButtonWriteTargetDetection;

/** Ask the blank whether it is this type, without writing anything.
 *
 * Masks the scheduler only around its own transaction.
 *
 * @param      host    OneWireHost instance, started
 * @param      target  Blank type to look for
 * @return     what is known before the write
 */
iButtonWriteTargetDetection
    ibutton_write_target_detect(OneWireHost* host, iButtonWriteTarget target);

/** What a write attempt may address, and who to tell about each try.
 *
 * Both callbacks get context, run on the worker thread and are never called with the
 * scheduler masked. target_cb may block, to let a listener repaint before the attempt starts.
 */
typedef struct {
    iButtonWriteTargetMask mask;
    void (*target_cb)(iButtonWriteTarget target, void* context);
    void* context;
    /** Polled between targets and during a long write; true stops it. May be NULL. */
    bool (*abort_cb)(void* context);
} iButtonWriteTargetContext;

/** Write a ROM onto one specific blank type and verify it by reading back.
 *
 * Call it only after ibutton_write_target_detect() did not rule the blank out: a writer that can
 * identify its blank does not check again.
 * Runs the whole command sequence for that blank, so the caller is responsible for the bus
 * being idle and for not interleaving anything else with it. Masks the scheduler while the
 * timing matters, so call it with the scheduler running: some blanks wait tens of milliseconds
 * between transactions, and an RW1990.1 blank that resets mid-write is retried for seconds.
 *
 * @param      host       OneWireHost instance
 * @param      target     Blank type to address; not RW057CM, which only the misc group writes
 * @param      data       ROM bytes to write
 * @param      data_size  Number of bytes
 * @param      write_ctx  Not NULL; its abort_cb is polled during a long write
 * @return     true if the blank accepted the data and read it back unchanged
 */
bool ibutton_write_target_write(
    OneWireHost* host,
    iButtonWriteTarget target,
    const uint8_t* data,
    size_t data_size,
    const iButtonWriteTargetContext* write_ctx);

#ifdef __cplusplus
}
#endif
