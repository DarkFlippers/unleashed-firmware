#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Stands in for the card's unknown per-sector seed: derived from the CUID */
uint16_t mf_classic_nonce_static_enc_seed(uint32_t cuid, uint8_t sector);

/**
 * Nested nonce of a Fudan FM11RF08S: derived from the sector seed and the sector key the AUTH
 * asks for, never 0. Teuwen, "MIFARE Classic: exposing the static encrypted nonce variant",
 * eprint 2024/1275, Listing 27 (predict_nt), rewritten to start from a per-sector seed.
 */
uint32_t mf_classic_nonce_static_enc(uint16_t seed, uint64_t key);

#ifdef __cplusplus
}
#endif
