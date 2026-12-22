#pragma once

#include "blank.h"

#ifdef __cplusplus
extern "C" {
#endif

/** An iButtonBlankWriter for the 8 bytes of any ROM; type is not used.
 *
 * Masks the whole standard write (~0.6 s), then only one transaction at a time in the low-power
 * retry for a blank that resets mid-write (~10 s, longer if it is slow to
 * answer), which is what polls abort_cb. */
iButtonBlankWriteResult rw1990_write_v1(
    OneWireHost* host,
    iButtonBlankKeyType type,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx);

/** Masks the scheduler itself. size is at most 8. True if a blank answered the reset; rom then
 * holds what it sent. */
bool rw1990_read_rom(OneWireHost* host, uint8_t* rom, size_t size);

/** Like rw1990_read_rom(), but true only if a second read agrees. */
bool rw1990_read_rom_steady(OneWireHost* host, uint8_t* rom, size_t size);

#ifdef __cplusplus
}
#endif
