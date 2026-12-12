#include "mf_classic_nonce_i.h"

#include <stdbool.h>

static const uint8_t mf_classic_nonce_sbox_a[16] =
    {0, 8, 9, 4, 6, 11, 1, 15, 12, 5, 2, 13, 10, 14, 3, 7};
static const uint8_t mf_classic_nonce_sbox_b[16] =
    {0, 13, 1, 14, 4, 10, 15, 7, 5, 3, 8, 6, 9, 2, 12, 11};

// The card's 16-bit LFSR, on a state kept in the nonce's byte order
static uint16_t mf_classic_nonce_lfsr16_next(uint16_t x, uint8_t steps) {
    while(steps--) {
        x = (uint16_t)((x >> 1) | (x << 15)) ^ ((x >> 3 ^ x >> 4 ^ x >> 6) & 0x80);
    }
    return x;
}

// Each key nibble XORs an S-box output into the state: low nibble through A and high through B on
// even bytes, swapped on odd ones
static uint16_t mf_classic_nonce_key_mix(uint64_t key, uint8_t byte_index) {
    const uint8_t byte = key >> (byte_index * 8);
    const uint8_t lo = byte & 0x0F;
    const uint8_t hi = byte >> 4;
    const bool even = (byte_index % 2) == 0;

    return even ? (mf_classic_nonce_sbox_a[lo] ^ (mf_classic_nonce_sbox_b[hi] << 4)) :
                  (mf_classic_nonce_sbox_b[lo] ^ (mf_classic_nonce_sbox_a[hi] << 4));
}

// Listing 27 run forward from the seed: per key byte, MSB first, 8 LFSR steps then the mix; then
// 14 steps. The low half is 16 steps on
static uint32_t mf_classic_nonce_static_enc_raw(uint16_t seed, uint64_t key) {
    uint16_t state = seed;
    for(int8_t byte_index = 5; byte_index >= 0; byte_index--) {
        state = mf_classic_nonce_lfsr16_next(state, 8);
        state ^= mf_classic_nonce_key_mix(key, byte_index);
    }
    state = mf_classic_nonce_lfsr16_next(state, 14);

    return (uint32_t)state << 16 | mf_classic_nonce_lfsr16_next(state, 16);
}

uint16_t mf_classic_nonce_static_enc_seed(uint32_t cuid, uint8_t sector) {
    // A real card's seeds have no known origin: any value fixed per card and sector will do.
    // Golden-ratio spread of the sector, then MurmurHash3's finalizer
    uint32_t x = cuid ^ (sector * 0x9E3779B9U);
    x ^= x >> 16;
    x *= 0x85EBCA6BU;
    x ^= x >> 13;
    x *= 0xC2B2AE35U;
    x ^= x >> 16;
    return (uint16_t)x;
}

uint32_t mf_classic_nonce_static_enc(uint16_t seed, uint64_t key) {
    const uint32_t nt = mf_classic_nonce_static_enc_raw(seed, key);
    // 0 is the LFSR's fixed point and the next nonces continue from this one, so all would be 0.
    // Exactly one seed per key lands there
    return nt ? nt : mf_classic_nonce_static_enc_raw(seed ^ 1, key);
}
