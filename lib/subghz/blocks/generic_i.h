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

#ifdef __cplusplus
}
#endif
