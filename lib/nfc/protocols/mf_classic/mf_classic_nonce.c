#include "mf_classic_nonce_i.h"

#include <nfc/helpers/crypto1.h>

#include <stdbool.h>

static const uint8_t mf_classic_nonce_sbox_a[16] =
    {0, 8, 9, 4, 6, 11, 1, 15, 12, 5, 2, 13, 10, 14, 3, 7};
static const uint8_t mf_classic_nonce_sbox_b[16] =
    {0, 13, 1, 14, 4, 10, 15, 7, 5, 3, 8, 6, 9, 2, 12, 11};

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
// 14 steps. A nonce's low half is its high half 16 steps on, and the 16-bit state is the low half
// of the PRNG word, so crypto1_prng_successor() steps it
static uint32_t mf_classic_nonce_static_enc_raw(uint16_t seed, uint64_t key) {
    uint16_t state = seed;
    for(int8_t byte_index = 5; byte_index >= 0; byte_index--) {
        state = (uint16_t)crypto1_prng_successor(state, 8);
        state ^= mf_classic_nonce_key_mix(key, byte_index);
    }

    return crypto1_prng_successor(state, 14 + 16);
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
    // 0 is not an LFSR nonce: the state never leaves it. Seed to state is a bijection, so exactly
    // one seed per key lands there and its neighbour does not. One call site lets it inline
    uint32_t nt;
    while(!(nt = mf_classic_nonce_static_enc_raw(seed, key))) {
        seed ^= 1;
    }
    return nt;
}
