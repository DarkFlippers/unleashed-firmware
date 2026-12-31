/** @file blank.h
 *
 * What the library knows about one blank type, declared in the blank's own file.
 *
 * To add a blank type:
 * 1. Append it to iButtonWriteTarget in ibutton_write_targets.h.
 * 2. Describe it in its own file here, and declare the description below.
 * 3. Add it to both tables in ibutton_write_targets.c, and to the settings page of the iButton
 *    app. The build fails until each lists it.
 * 4. If it takes Dallas keys, name it in the write_targets of the Dallas protocols it can carry.
 * 5. Bump the API minor version, as the enum is public, and update the iButton unit tests.
 * 6. Add it to documentation/iButtonBlanks.md, and update the date and version there.
 */

#pragma once

#include "../../ibutton_write_targets.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IBUTTON_BLANK_ROM_SIZE 8U

/** The key a blank is written with, and the form its writer gets the data in. */
typedef enum {
    iButtonBlankKeyTypeNone, /**< No blank carries it; what an omitted field means */
    iButtonBlankKeyTypeDallas, /**< The IBUTTON_BLANK_ROM_SIZE ROM bytes */
    iButtonBlankKeyTypeCyfral, /**< The 2 code bytes, in key file order */
    iButtonBlankKeyTypeMetakom, /**< The 4 code bytes, in key file order */

    iButtonBlankKeyTypeMax,
} iButtonBlankKeyType;

typedef enum {
    iButtonBlankWriteFailed, /**< Not written: the next type is tried, unless this one identified itself */
    /** The blank holds the key; for a confirm_by_code blank, it took the write */
    iButtonBlankWriteDone,
    /** The blank took, or may have taken, part of the key: another type's writer could only undo
     * it, so none is tried */
    iButtonBlankWriteUnfinished,
} iButtonBlankWriteResult;

/** Write a key and verify it.
 *
 * Called with the scheduler running: a writer masks only what its timing needs. The host is started,
 * but keeps the slot timings of the writer before, so set them. Long writes poll
 * ibutton_blank_write_aborted(), and wait with ibutton_blank_write_delay().
 */
typedef iButtonBlankWriteResult (*iButtonBlankWriter)(
    OneWireHost* host,
    iButtonBlankKeyType type,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx);

typedef struct {
    const char* name;

    /** Tried when the user has expressed no preference, or did so before this type existed. */
    bool enabled_by_default;

    /** Ask the blank whether it is this type, without writing anything. A blank that says yes is
     * tried as no other type. NULL if the type cannot tell: it is written and read back. */
    bool (*identify)(OneWireHost* host);

    /** The writer alone cannot tell this type from another one that takes the same write: only
     * the blank sending the code proves it, so write must end by powering it up. For Cyfral and
     * Metakom only: nothing listens for a Dallas key. */
    bool confirm_by_code;

    /** NULL for a key type this blank cannot carry. */
    iButtonBlankWriter write[iButtonBlankKeyTypeMax];
} iButtonBlank;

/** For a writer to poll: true if the write should be given up. */
static inline bool ibutton_blank_write_aborted(const iButtonWriteTargetContext* write_ctx) {
    return write_ctx->abort_cb && write_ctx->abort_cb(write_ctx->context);
}

/** Wait, polling for an abort. Call it with the scheduler running.
 *
 * @return     false if the write should be given up, which may cut the wait short
 */
bool ibutton_blank_write_delay(const iButtonWriteTargetContext* write_ctx, uint32_t ms);

extern const iButtonBlank ibutton_blank_rw1990_1;
extern const iButtonBlank ibutton_blank_rw1990_2;
extern const iButtonBlank ibutton_blank_tm2004;
extern const iButtonBlank ibutton_blank_tm01x;
extern const iButtonBlank ibutton_blank_arctic_bear;
extern const iButtonBlank ibutton_blank_rw057cm;

#ifdef __cplusplus
}
#endif
