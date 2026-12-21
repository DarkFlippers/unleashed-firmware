#include "ibutton_write_targets.h"

#include <furi.h>

#include "protocols/blanks/arctic_bear.h"
#include "protocols/blanks/rw1990.h"
#include "protocols/blanks/tm01x.h"
#include "protocols/blanks/tm2004.h"

// Strictly less than: IBUTTON_WRITE_TARGET_MASK_ALL shifts by iButtonWriteTargetMax, and a
// shift by the full width of the type is undefined.
_Static_assert(
    iButtonWriteTargetMax < 32,
    "A write target mask is a uint32_t, so there is room for 31 targets");

// Saved masks store these as bit positions, so appending is free but reordering silently
// reinterprets every existing settings file - see ibutton_settings.c.
_Static_assert(
    iButtonWriteTargetRW1990_1 == 0 && iButtonWriteTargetRW1990_2 == 1 &&
        iButtonWriteTargetTM2004 == 2 && iButtonWriteTargetTM01x == 3 &&
        iButtonWriteTargetArcticBear == 4 && iButtonWriteTargetRW057CM == 5,
    "Saved masks pin these bit positions - append new targets, never reorder");

static const char* const ibutton_write_target_names[iButtonWriteTargetMax] = {
    [iButtonWriteTargetRW1990_1] = "RW1990.1",
    [iButtonWriteTargetRW1990_2] = "RW1990.2",
    [iButtonWriteTargetTM2004] = "TM2004",
    [iButtonWriteTargetTM01x] = "TM01x",
    [iButtonWriteTargetArcticBear] = "Arctic Bear",
    [iButtonWriteTargetRW057CM] = "RW057CM",
};

// Targets that identify the blank go first, so a blank one of them claims never gets the
// commands of the writers that cannot check. RW057CM stays last: it sends RW1990.1 commands to
// any blank that answers and takes seconds, so a TM01x blank gets its own write first; and the
// misc group's listen for its code leaves the iButton pin analog, with no bus restart after it.
static const iButtonWriteTarget ibutton_write_target_order[] = {
    iButtonWriteTargetArcticBear,
    iButtonWriteTargetRW1990_1,
    iButtonWriteTargetRW1990_2,
    iButtonWriteTargetTM2004,
    iButtonWriteTargetTM01x,
    iButtonWriteTargetRW057CM,
};

// Sized by its rows, so a target appended without a row here fails the build.
_Static_assert(
    COUNT_OF(ibutton_write_target_order) == iButtonWriteTargetMax,
    "List every write target in the attempt order");

// No default: appending a target fails the build until someone decides this, rather than
// silently shipping it enabled. Saved files older than the target take this answer too, see
// ibutton_settings.c.
static bool ibutton_write_target_is_default(iButtonWriteTarget target) {
    switch(target) {
    case iButtonWriteTargetRW1990_1:
    case iButtonWriteTargetRW1990_2:
    case iButtonWriteTargetTM2004:
    case iButtonWriteTargetTM01x:
        // Each ran unconditionally for the protocols that list it, so all stay on by default.
        return true;
    case iButtonWriteTargetArcticBear:
        // Other blanks only get its identify query, which writes nothing.
        return true;
    case iButtonWriteTargetRW057CM:
        // Off: a plain RW1990.1 on the reader would be recoded with the key's Dallas ROM, and the
        // write would still report failure.
        return false;
    case iButtonWriteTargetMax:
        break;
    }

    furi_crash("Unknown write target");
}

iButtonWriteTargetMask ibutton_write_targets_default(void) {
    iButtonWriteTargetMask mask = 0;

    for(iButtonWriteTarget target = 0; target < iButtonWriteTargetMax; target++) {
        if(ibutton_write_target_is_default(target)) mask |= IBUTTON_WRITE_TARGET_BIT(target);
    }

    return mask;
}

const char* ibutton_write_target_name(iButtonWriteTarget target) {
    furi_check(target < iButtonWriteTargetMax);

    const char* name = ibutton_write_target_names[target];
    furi_check(name); // catches a target appended without a row above

    return name;
}

iButtonWriteTarget ibutton_write_target_by_order(size_t index) {
    furi_check(index < iButtonWriteTargetMax);

    return ibutton_write_target_order[index];
}

// No default: an appended target fails the build until someone says whether it can identify.
iButtonWriteTargetDetection
    ibutton_write_target_detect(OneWireHost* host, iButtonWriteTarget target) {
    furi_check(host);

    switch(target) {
    case iButtonWriteTargetRW1990_1:
    case iButtonWriteTargetRW1990_2:
    case iButtonWriteTargetTM2004:
    case iButtonWriteTargetTM01x:
    case iButtonWriteTargetRW057CM:
        return iButtonWriteTargetDetectionUnknown;
    case iButtonWriteTargetArcticBear:
        return arctic_bear_identify(host) ? iButtonWriteTargetDetectionIdentified :
                                            iButtonWriteTargetDetectionAbsent;
    case iButtonWriteTargetMax:
        break;
    }

    furi_crash("Unknown write target");
}

typedef bool (*iButtonBlankWriter)(OneWireHost* host, const uint8_t* data, size_t data_size);

static bool ibutton_write_target_write_masked(
    iButtonBlankWriter writer,
    OneWireHost* host,
    const uint8_t* data,
    size_t data_size) {
    FURI_CRITICAL_ENTER();
    const bool success = writer(host, data, data_size);
    FURI_CRITICAL_EXIT();

    return success;
}

bool ibutton_write_target_write(
    OneWireHost* host,
    iButtonWriteTarget target,
    const uint8_t* data,
    size_t data_size,
    const iButtonWriteTargetContext* write_ctx) {
    furi_check(host);
    furi_check(data);
    furi_check(write_ctx);

    // No default: -Wswitch is an error here, so a target appended to the enum fails the build
    // until it is wired to a writer, rather than silently doing nothing.
    switch(target) {
    case iButtonWriteTargetRW1990_1:
        // Masks the scheduler itself
        return rw1990_write_v1(host, data, data_size, write_ctx->abort_cb, write_ctx->context);
    case iButtonWriteTargetRW1990_2:
        return ibutton_write_target_write_masked(rw1990_write_v2, host, data, data_size);
    case iButtonWriteTargetTM2004:
        return ibutton_write_target_write_masked(tm2004_write, host, data, data_size);
    case iButtonWriteTargetTM01x:
        return ibutton_write_target_write_masked(tm01x_write_dallas, host, data, data_size);
    case iButtonWriteTargetArcticBear:
        // Masks the scheduler itself: its commit wait must run unmasked
        return arctic_bear_write(host, data, data_size);
    case iButtonWriteTargetRW057CM:
        // Unreachable: no Dallas protocol lists it. The misc group writes it for Cyfral and
        // Metakom keys, then listens for the code.
    case iButtonWriteTargetMax:
        break;
    }

    furi_crash("Unknown write target");
}
