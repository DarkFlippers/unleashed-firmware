#include "blank.h"

#include <furi.h>

#define BLANK_ABORT_POLL_MS 50

bool ibutton_blank_write_delay(const iButtonWriteTargetContext* write_ctx, uint32_t ms) {
    while(ms) {
        const uint32_t wait = MIN(ms, (uint32_t)BLANK_ABORT_POLL_MS);
        furi_delay_ms(wait);
        ms -= wait;
        if(ibutton_blank_write_aborted(write_ctx)) return false;
    }

    return true;
}
