#pragma once

#include <stddef.h>

#include <one_wire/one_wire_host.h>

/** Ask the blank whether it is an Arctic Bear. Writes nothing, so any blank can be asked.
 *
 * @return     true if it answered as one
 */
bool arctic_bear_identify(OneWireHost* host);

/** Write a DS1990 ROM onto a blank arctic_bear_identify() accepted, and verify it by reading back.
 *
 * Waits out the commit before the read-back, so call it with the scheduler running, never inside
 * a critical section.
 *
 * @param      data_size  Must be 8
 * @return     true if the read-back matches
 */
bool arctic_bear_write(OneWireHost* host, const uint8_t* data, size_t data_size);
