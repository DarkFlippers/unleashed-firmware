#pragma once

#include <stddef.h>

#include <one_wire/one_wire_host.h>

/** True to stop a write that is taking seconds. */
typedef bool (*Rw1990AbortCallback)(void* context);

/** Masks the scheduler itself: the whole standard write (~0.6 s), then only one transaction
 * at a time in the low-power retry for a blank that resets mid-write (~10 s), so call it with
 * the scheduler running. abort_cb, if not NULL, is polled during that retry. */
bool rw1990_write_v1(
    OneWireHost* host,
    const uint8_t* data,
    size_t data_size,
    Rw1990AbortCallback abort_cb,
    void* context);

/** Masks the scheduler itself. size is at most 8. True if a blank answered the reset; rom then
 * holds what it sent. */
bool rw1990_read_rom(OneWireHost* host, uint8_t* rom, size_t size);

/** Expects the caller to mask the scheduler. */
bool rw1990_write_v2(OneWireHost* host, const uint8_t* data, size_t data_size);
