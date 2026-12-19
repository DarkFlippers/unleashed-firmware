#include "mf_classic_nonce_i.h"

#include <nfc/helpers/crypto1.h>

// Listing 27's S-boxes A and B side by side: A in the low nibble, B in the high
#define SBOX(a, b) ((a) | (b) << 4)
static const uint8_t mf_classic_nonce_sbox[16] = {
    SBOX(0, 0),
    SBOX(8, 13),
    SBOX(9, 1),
    SBOX(4, 14),
    SBOX(6, 4),
    SBOX(11, 10),
    SBOX(1, 15),
    SBOX(15, 7),
    SBOX(12, 5),
    SBOX(5, 3),
    SBOX(2, 8),
    SBOX(13, 6),
    SBOX(10, 9),
    SBOX(14, 2),
    SBOX(3, 12),
    SBOX(7, 11),
};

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

// Listing 27 run forward from the seed: per key byte, MSB first, 8 LFSR steps then the mix; then
// 14 steps. A nonce's low half is its high half 16 steps on, and the 16-bit state is the low half
// of the PRNG word, so crypto1_prng_successor() steps it and never lets the upper bits in
uint32_t mf_classic_nonce_static_enc(uint16_t seed, uint64_t key) {
    uint32_t state = seed;
    for(uint32_t byte_index = 6; byte_index--;) {
        state = crypto1_prng_successor(state, 8);
        const uint8_t byte = key >> 40;
        key <<= 8;
        // Each nibble XORs an S-box output into the state: low through A and high through B on
        // even bytes, swapped on odd ones
        const uint32_t odd = (byte_index & 1) * 4;
        state ^= ((mf_classic_nonce_sbox[byte & 0x0F] >> odd) & 0x0F) |
                 ((mf_classic_nonce_sbox[byte >> 4] << odd) & 0xF0);
    }

    const uint32_t nt = crypto1_prng_successor(state, 14 + 16);
    // 0 is not an LFSR nonce: the state never leaves it. The state is linear in the seed, so per
    // key one seed lands there, and seed ^ 1 always ends on successor(1, 6 * 8 + 14 + 16)
    return nt ? nt : 0x5EEE704F;
}
