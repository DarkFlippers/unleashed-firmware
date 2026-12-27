#pragma once

#include "generic.h"

#ifdef __cplusplus
extern "C" {
#endif

// .sub files store 64-bit fields as 8 big-endian hex bytes

bool subghz_block_generic_write_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t value);

bool subghz_block_generic_update_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t value);

bool subghz_block_generic_insert_or_update_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t value);

/** Leaves value untouched when the read fails */
bool subghz_block_generic_read_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t* value);

/** Move a rolling counter to the value to send next
 *
 * The counter edited in Signal Settings if there is one, else the counter plus the multiplier, or
 * the next OFEX value. Past max or below 0 it goes to 0. Multiplier 0 keeps it: the app restores
 * the original button that way.
 */
void subghz_block_generic_step_counter(uint32_t* cnt, uint32_t max);

/** The OFEX (overflow experimental) sequence: 0, 1, max - 1, max. Other values go to max - 1 */
void subghz_block_generic_step_counter_ofex(uint32_t* cnt, uint32_t max);

#ifdef __cplusplus
}
#endif
