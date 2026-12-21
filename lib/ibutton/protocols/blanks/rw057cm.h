#pragma once

#include <stdint.h>

#include <one_wire/one_wire_host.h>

#include "rw1990.h"

/*
 * An RW057CM is a universal blank: written as an RW1990.1, it sends the Cyfral or Metakom code its
 * ROM lays out. Sniffed from a DUBL 057-2.1 and a TMD-5S, which both lay a Cyfral code out as
 * {01, c0, c1, 01, 00, 00, 00, CRC} and a Metakom one as {01, m0, m1, m2, m3, 00, 00, CRC}.
 *
 * After a power-up it sends its code and ignores 1-Wire, unless the line is held low for 100-150 ms
 * ending 300-350 ms after the power-up, then reset from within ~5 ms of the release: it answers the
 * 3rd reset (measured on a Flipper). After a write it sends no code until it is powered off; then
 * it sends the new one.
 *
 * Each writer power-cycles and wakes the blank (~1.1 s), writes the ROM as an RW1990.1 unless the
 * blank already holds it, and power-cycles it again (~0.75 s). The long lows drive the iButton pin
 * directly, so host must be started on that pin; they are waited out unmasked, so call it with the
 * scheduler running. abort_cb, if not NULL, is polled once the blank is woken and during
 * rw1990_write_v1()'s low-power retry.
 *
 * On true the blank restarts with the ROM: an RW057CM then sends its code, while any other blank
 * that takes an RW1990.1 write sends nothing, so only hearing the code proves the write.
 */

/** @param code  The 2 code bytes, in key file order */
bool rw057cm_write_cyfral(
    OneWireHost* host,
    const uint8_t* code,
    Rw1990AbortCallback abort_cb,
    void* context);

/** @param code  The 4 code bytes, in key file order */
bool rw057cm_write_metakom(
    OneWireHost* host,
    const uint8_t* code,
    Rw1990AbortCallback abort_cb,
    void* context);
