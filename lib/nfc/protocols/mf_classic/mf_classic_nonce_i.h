#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Per-sector seed of the static encrypted nonce: fixed for a card and sector */
uint16_t mf_classic_nonce_static_enc_seed(uint32_t cuid, uint8_t sector);

/**
 * Nested nonce of a Fudan FM11RF08S: derived from the sector seed and the sector key the AUTH
 * asks for, never 0. Teuwen, "MIFARE Classic: exposing the static encrypted nonce variant",
 * eprint 2024/1275, Listing 27.
 */
uint32_t mf_classic_nonce_static_enc(uint16_t seed, uint64_t key);

#ifdef __cplusplus
}
#endif
