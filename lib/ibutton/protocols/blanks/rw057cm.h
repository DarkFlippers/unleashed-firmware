#pragma once

#include <stddef.h>
#include <stdint.h>

#include <one_wire/one_wire_host.h>

#include "../../ibutton_write_targets.h"

/*
 * An RW057CM is a universal blank: written as an RW1990.1, it sends the Cyfral or Metakom code its
 * ROM lays out. Sniffed from a DUBL 057-2.1 and a TMD-5S.
 *
 * After a power-up it sends its code and ignores 1-Wire, unless the line is held low for 100-150 ms
 * ending 300-350 ms after the power-up, then reset from within ~5 ms of the release: it answers the
 * 3rd reset (measured on a Flipper). After a write it sends no code until it is powered off; then
 * it sends the new one.
 */

#define RW057CM_ROM_SIZE 8U

/** Lay out a Cyfral code as the ROM that makes the blank send it.
 *
 * @param[out] rom   {01, c0, c1, 01, 00, 00, 00, CRC}, as both duplicators write it
 * @param      code  The 2 code bytes, in key file order
 */
void rw057cm_rom_from_cyfral(uint8_t rom[RW057CM_ROM_SIZE], const uint8_t* code);

/** Lay out a Metakom code as the ROM that makes the blank send it.
 *
 * @param[out] rom   {01, m0, m1, m2, m3, 00, 00, CRC}, as both duplicators write it
 * @param      code  The 4 code bytes, in key file order
 */
void rw057cm_rom_from_metakom(uint8_t rom[RW057CM_ROM_SIZE], const uint8_t* code);

/** Power-cycle and wake the blank, write the ROM as an RW1990.1 unless it already holds it,
 * and power-cycle it again.
 *
 * Takes ~1.1 s before the write and ~0.75 s after it.
 *
 * Drives the iButton pin directly for the long lows, so the host must run on it, started.
 * Waits out those lows unmasked, so call it with the scheduler running.
 * On true the blank restarts with the ROM: an RW057CM then sends its code, while any other blank
 * that takes an RW1990.1 write sends nothing, so only hearing the code proves the write.
 *
 * @param      host       OneWireHost instance on the iButton pin, started
 * @param      rom        ROM to write, from rw057cm_rom_from_cyfral() or rw057cm_rom_from_metakom()
 * @param      rom_size   Must be RW057CM_ROM_SIZE
 * @param      write_ctx  Not NULL; its abort_cb is polled once the blank is woken and during the write
 * @return     true if the blank holds the ROM: written now, or already
 */
bool rw057cm_write(
    OneWireHost* host,
    const uint8_t* rom,
    size_t rom_size,
    const iButtonWriteTargetContext* write_ctx);
