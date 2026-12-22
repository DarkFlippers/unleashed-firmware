#include "ibutton_write_targets_i.h"

#include <furi.h>

// Strictly less than: IBUTTON_WRITE_TARGET_MASK_ALL shifts by iButtonWriteTargetMax, and a
// shift by the full width of the type is undefined.
_Static_assert(
    iButtonWriteTargetMax < 32,
    "A write target mask is a uint32_t, so there is room for 31 targets");

// The value of each target is its bit in the user's saved settings, so a new one may only be
// appended. Inserting or reordering would hand every saved file a different set of blanks.
_Static_assert(
    iButtonWriteTargetRW1990_1 == 0 && iButtonWriteTargetRW1990_2 == 1 &&
        iButtonWriteTargetTM2004 == 2 && iButtonWriteTargetTM01x == 3 &&
        iButtonWriteTargetArcticBear == 4 && iButtonWriteTargetRW057CM == 5,
    "Write target values are saved in the settings file: append, never reorder");

static const iButtonBlank* const ibutton_blanks[] = {
    [iButtonWriteTargetRW1990_1] = &ibutton_blank_rw1990_1,
    [iButtonWriteTargetRW1990_2] = &ibutton_blank_rw1990_2,
    [iButtonWriteTargetTM2004] = &ibutton_blank_tm2004,
    [iButtonWriteTargetTM01x] = &ibutton_blank_tm01x,
    [iButtonWriteTargetArcticBear] = &ibutton_blank_arctic_bear,
    [iButtonWriteTargetRW057CM] = &ibutton_blank_rw057cm,
};

_Static_assert(
    COUNT_OF(ibutton_blanks) == iButtonWriteTargetMax,
    "Every write target needs its blank here");

// A type that identifies its blank goes first: the blank then never sees the write commands of
// the writers that cannot check. RW057CM stays last: it sends RW1990.1 commands to any blank that
// answers and takes seconds, so a TM01x blank gets its own write first.
static const iButtonWriteTarget ibutton_write_target_order[] = {
    iButtonWriteTargetArcticBear,
    iButtonWriteTargetRW1990_1,
    iButtonWriteTargetRW1990_2,
    iButtonWriteTargetTM2004,
    iButtonWriteTargetTM01x,
    iButtonWriteTargetRW057CM,
};

_Static_assert(
    COUNT_OF(ibutton_write_target_order) == iButtonWriteTargetMax,
    "Every write target needs a place in the attempt order");

iButtonWriteTargetMask ibutton_write_targets_default(void) {
    iButtonWriteTargetMask mask = 0;

    for(iButtonWriteTarget target = 0; target < iButtonWriteTargetMax; target++) {
        if(ibutton_blanks[target]->enabled_by_default) mask |= IBUTTON_WRITE_TARGET_BIT(target);
    }

    return mask;
}

const char* ibutton_write_target_name(iButtonWriteTarget target) {
    furi_check(target < iButtonWriteTargetMax);

    return ibutton_blanks[target]->name;
}

iButtonWriteTargetMask ibutton_write_targets_for_key_type(iButtonBlankKeyType type) {
    furi_check(type < iButtonBlankKeyTypeMax);

    iButtonWriteTargetMask mask = 0;

    for(iButtonWriteTarget target = 0; target < iButtonWriteTargetMax; target++) {
        if(ibutton_blanks[target]->write[type]) mask |= IBUTTON_WRITE_TARGET_BIT(target);
    }

    return mask;
}

iButtonWriteTarget ibutton_write_target_by_order(size_t index) {
    furi_check(index < iButtonWriteTargetMax);

    return ibutton_write_target_order[index];
}

bool ibutton_write_targets_write(
    OneWireHost* host,
    const iButtonWriteTargetRequest* request,
    const iButtonWriteTargetContext* write_ctx) {
    furi_check(host);
    furi_check(request);
    furi_check(write_ctx);

    // Checked for every target, not just those tried: a wrong request must not depend on the
    // user's settings to show, or show only after a blank has been written
    furi_check(!(request->targets & ~ibutton_write_targets_for_key_type(request->type)));
    for(iButtonWriteTarget target = 0; target < iButtonWriteTargetMax; target++) {
        if(!(request->targets & IBUTTON_WRITE_TARGET_BIT(target))) continue;
        furi_check(!ibutton_blanks[target]->confirm_by_code || request->hears_code);
    }

    // Nothing to try: return before touching the bus rather than starting it, waiting out
    // the settle and looping over an empty mask.
    const iButtonWriteTargetMask mask = request->targets & write_ctx->mask;
    if(!mask) return false;

    bool success = false;

    onewire_host_start(host);
    furi_delay_ms(100);

    for(size_t i = 0; i < iButtonWriteTargetMax && !success; i++) {
        const iButtonWriteTarget target = ibutton_write_target_by_order(i);
        if(!(mask & IBUTTON_WRITE_TARGET_BIT(target))) continue;
        if(ibutton_blank_write_aborted(write_ctx)) break;

        const iButtonBlank* blank = ibutton_blanks[target];

        // Before the announcement, so a type the blank rules out costs no repaint.
        if(blank->identify && !blank->identify(host)) continue;

        // Announced before the write masks the scheduler: the callback may block to let a
        // listener repaint before the attempt starts.
        if(write_ctx->target_cb) write_ctx->target_cb(target, write_ctx->context);

        const iButtonBlankWriteResult result =
            blank->write[request->type](host, request->type, request->data, write_ctx);
        success = result == iButtonBlankWriteDone;

        if(success && blank->confirm_by_code) {
            success = request->hears_code(request->context);
            // Listening took the pin, which the next target needs back
            if(!success) onewire_host_start(host);
        }

        // Identified or partly written, it is this type even if the write failed: the other
        // writers' commands are not for it.
        if(blank->identify || result == iButtonBlankWriteUnfinished) break;
    }

    // TM01x timings would sample a key's presence too late in the next read
    onewire_host_set_timings_default(host);
    onewire_host_stop(host);

    return success;
}
