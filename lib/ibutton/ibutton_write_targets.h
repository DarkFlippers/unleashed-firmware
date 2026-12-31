/** @file ibutton_write_targets.h
 *
 * Blank chip types a key can be written onto.
 *
 * A Dallas key carries no hint of which blank is in front of the reader, so a write attempt
 * tries each enabled target in a fixed order and keeps the one whose read-back matches; a blank
 * that identifies itself, or took part of the key, ends the pass. A target is what the user enables
 * or disables in settings, and the enum value is the bit position in the saved mask - so append new
 * ones at the end, and see ibutton_settings.c for what that means for an existing settings file.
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

/** What a write attempt may address, and who to tell about each try.
 *
 * Both callbacks get context, run on the worker thread and are never called with the
 * scheduler masked. target_cb may block, to let a listener repaint before the attempt starts.
 */
typedef struct {
    iButtonWriteTargetMask mask;
    void (*target_cb)(iButtonWriteTarget target, void* context);
    void* context;
    /** Polled between targets and during a long write; true stops it, and it must stay true.
     * May be NULL. */
    bool (*abort_cb)(void* context);
} iButtonWriteTargetContext;

#ifdef __cplusplus
}
#endif
