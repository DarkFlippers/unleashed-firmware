// Line-code core for NERO Intro II, originally from DarkFlippers/unleashed-firmware PR #1190
// by Alexey Ashurok (aotd1), refined against Intro 8501-1 captures.
// Standalone C, no furi dependency.
#include "nero_intro_ii_code.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

#define INTRO_CHIP_US         125
#define INTRO_GAP_US          1500
#define INTRO_LONG_IDLE_US    50000
#define INTRO_BIAS_MAX_US     32
#define INTRO_SYNC_BITS       255
/* Four 64-chip anchors across the 255-chip sync (ending at chips 68, 131, 192 and 255).
 * Skipping the leading 4 chips avoids AGC warmup and high-idle merging on the first edge;
 * matching later anchors recovers back-to-back frames separated by ~900us gaps. */
#define INTRO_SYNC_BLOCK_A    UINT64_C(0x3E87126D6F634BB9)
#define INTRO_SYNC_BLOCK_B    UINT64_C(0xCABF810614791656)
#define INTRO_SYNC_BLOCK_C    UINT64_C(0xC6F6B648E17CAE68)
#define INTRO_SYNC_BLOCK_D    UINT64_C(0x4F143040FEA99DD1)
#define INTRO_MAX_CORRECTIONS 12
#define INTRO_PATH_CENTER     (NERO_INTRO_II_PATHS / 2)

/* Symbol 0x20 (complement of phase 0) ends in six zeros, so its first separator chip is 1
 * (`11` instead of `01`) to cap low runs at 6 chips across the frame. */
#define INTRO_SYMBOL_INV_ZERO 0x20u

/* The app links without libgcc, so __builtin_popcountll would leave __popcountdi2 unresolved */
static unsigned intro_popcount64(uint64_t value) {
    value = value - ((value >> 1) & UINT64_C(0x5555555555555555));
    value = (value & UINT64_C(0x3333333333333333)) + ((value >> 2) & UINT64_C(0x3333333333333333));
    value = (value + (value >> 4)) & UINT64_C(0x0f0f0f0f0f0f0f0f);
    return (unsigned)((value * UINT64_C(0x0101010101010101)) >> 56);
}

/* 64-ary bi-orthogonal CCSK alphabet: the 32 even cyclic phases (2 * k, k = 0..31) of the
 * degree-6 m-sequence starting at 000001, followed by their 32 bitwise complements (0x20 | k).
 * Symbol bits 4..0 are k, bit 5 is inversion; an 88-bit (11-byte) packet is sliced LSB-first
 * at 6 bits per symbol, leaving bits 5..4 of symbol 14 zero-padded (values 0..15). */
static const uint64_t intro_words[64] = {
    UINT64_C(0x0218a7a392dd9abf), UINT64_C(0x08629e8e4b766afc), UINT64_C(0x218a7a392dd9abf0),
    UINT64_C(0x0629e8e4b766afc1), UINT64_C(0x18a7a392dd9abf04), UINT64_C(0x629e8e4b766afc10),
    UINT64_C(0x0a7a392dd9abf043), UINT64_C(0x29e8e4b766afc10c), UINT64_C(0x27a392dd9abf0431),
    UINT64_C(0x1e8e4b766afc10c5), UINT64_C(0x7a392dd9abf04314), UINT64_C(0x68e4b766afc10c53),
    UINT64_C(0x2392dd9abf04314f), UINT64_C(0x0e4b766afc10c53d), UINT64_C(0x392dd9abf04314f4),
    UINT64_C(0x64b766afc10c53d1), UINT64_C(0x12dd9abf04314f47), UINT64_C(0x4b766afc10c53d1c),
    UINT64_C(0x2dd9abf04314f472), UINT64_C(0x3766afc10c53d1c9), UINT64_C(0x5d9abf04314f4725),
    UINT64_C(0x766afc10c53d1c96), UINT64_C(0x59abf04314f4725b), UINT64_C(0x66afc10c53d1c96e),
    UINT64_C(0x1abf04314f4725bb), UINT64_C(0x6afc10c53d1c96ec), UINT64_C(0x2bf04314f4725bb3),
    UINT64_C(0x2fc10c53d1c96ecd), UINT64_C(0x3f04314f4725bb35), UINT64_C(0x7c10c53d1c96ecd5),
    UINT64_C(0x704314f4725bb357), UINT64_C(0x410c53d1c96ecd5f), UINT64_C(0x7de7585c6d226540),
    UINT64_C(0x779d6171b4899503), UINT64_C(0x5e7585c6d226540f), UINT64_C(0x79d6171b4899503e),
    UINT64_C(0x67585c6d226540fb), UINT64_C(0x1d6171b4899503ef), UINT64_C(0x7585c6d226540fbc),
    UINT64_C(0x56171b4899503ef3), UINT64_C(0x585c6d226540fbce), UINT64_C(0x6171b4899503ef3a),
    UINT64_C(0x05c6d226540fbceb), UINT64_C(0x171b4899503ef3ac), UINT64_C(0x5c6d226540fbceb0),
    UINT64_C(0x71b4899503ef3ac2), UINT64_C(0x46d226540fbceb0b), UINT64_C(0x1b4899503ef3ac2e),
    UINT64_C(0x6d226540fbceb0b8), UINT64_C(0x34899503ef3ac2e3), UINT64_C(0x5226540fbceb0b8d),
    UINT64_C(0x4899503ef3ac2e36), UINT64_C(0x226540fbceb0b8da), UINT64_C(0x099503ef3ac2e369),
    UINT64_C(0x26540fbceb0b8da4), UINT64_C(0x19503ef3ac2e3691), UINT64_C(0x6540fbceb0b8da44),
    UINT64_C(0x1503ef3ac2e36913), UINT64_C(0x540fbceb0b8da44c), UINT64_C(0x503ef3ac2e369132),
    UINT64_C(0x40fbceb0b8da44ca), UINT64_C(0x03ef3ac2e369132a), UINT64_C(0x0fbceb0b8da44ca8),
    UINT64_C(0x3ef3ac2e369132a0),
};

/* Maps 6-bit LFSR initial state (word >> 57) to k in 0..31, or 0xff for unused odd phases. */
static const uint8_t intro_init_to_k[64] = {
    0xff, 0x00, 0xff, 0x03, 0x01, 0x06, 0xff, 0x0d, 0xff, 0x10, 0xff, 0xff, 0x04, 0x18, 0xff, 0x09,
    0x02, 0x0c, 0xff, 0x08, 0x07, 0x1a, 0x12, 0x1b, 0xff, 0xff, 0xff, 0x13, 0x0e, 0xff, 0xff, 0x1c,
    0x1f, 0xff, 0xff, 0xff, 0xff, 0x11, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x16, 0xff, 0x14, 0xff,
    0xff, 0x05, 0x0f, 0x17, 0x0b, 0x19, 0xff, 0xff, 0x1e, 0xff, 0xff, 0x15, 0xff, 0x0a, 0x1d, 0xff,
};

static uint64_t intro_read(const uint8_t* bits, unsigned count) {
    uint64_t word = 0;
    for(unsigned i = 0; i < count; i++)
        word = (word << 1) | bits[i];
    return word;
}

/* Remove a bit addressed from the MSB. */
static uint64_t intro_remove(uint64_t word, unsigned width, unsigned index) {
    unsigned shift = width - index - 1;
    uint64_t low = word & ((UINT64_C(1) << shift) - 1);
    uint64_t high = shift == 63 ? 0 : word >> (shift + 1);
    return (high << shift) | low;
}

static uint64_t intro_insert(uint64_t word, unsigned width, unsigned index, bool bit) {
    unsigned shift = width - index;
    uint64_t low = word & ((UINT64_C(1) << shift) - 1);
    uint64_t high = word >> shift;
    return (high << (shift + 1)) | ((uint64_t)bit << shift) | low;
}

static void intro_candidate(
    uint8_t candidate,
    unsigned distance,
    uint8_t* symbol,
    unsigned* best,
    bool* ambiguous) {
    if(distance < *best) {
        *best = distance;
        *symbol = candidate;
        *ambiguous = false;
    } else if(distance == *best && candidate != *symbol) {
        *ambiguous = true;
    }
}

/* A 63-chip word's first six bits leave at most two exact alphabet candidates. */
static void intro_exact(
    uint64_t word,
    unsigned alphabet_size,
    uint8_t* symbol,
    unsigned* best,
    bool* ambiguous) {
    uint8_t prefix = (uint8_t)(word >> 57) & 0x3fu;
    uint8_t k = intro_init_to_k[prefix];
    if(k < alphabet_size && intro_words[k] == word) {
        intro_candidate(k, 1, symbol, best, ambiguous);
    }
    uint8_t inv_k = intro_init_to_k[prefix ^ 0x3fu];
    if(inv_k < 32u) {
        uint8_t inverted = 0x20u | inv_k;
        if(inverted < alphabet_size && intro_words[inverted] == word) {
            intro_candidate(inverted, 1, symbol, best, ambiguous);
        }
    }
}

static bool intro_match(
    const uint8_t* bits,
    unsigned width,
    unsigned alphabet_size,
    uint8_t* symbol,
    unsigned* errors,
    bool* ambiguous) {
    uint64_t received = intro_read(bits, width);
    unsigned best = UINT_MAX;
    *ambiguous = false;
    *symbol = 0;
    if(width == 63) {
        for(unsigned value = 0; value < alphabet_size; value++) {
            unsigned distance = intro_popcount64(received ^ intro_words[value]);
            intro_candidate((uint8_t)value, distance, symbol, &best, ambiguous);
        }
        if(best > 2) return false;
    } else if(width == 64) {
        for(unsigned i = 0; i < 64; i++) {
            intro_exact(intro_remove(received, 64, i), alphabet_size, symbol, &best, ambiguous);
        }
        if(best != 1) return false;
    } else {
        for(unsigned i = 0; i <= 62; i++) {
            intro_exact(
                intro_insert(received, 62, i, false), alphabet_size, symbol, &best, ambiguous);
            intro_exact(
                intro_insert(received, 62, i, true), alphabet_size, symbol, &best, ambiguous);
        }
        if(best != 1) return false;
    }
    *errors = best;
    return true;
}

static bool intro_finish(NeroIntroIICode* instance, NeroIntroIIFrame* frame) {
    if(instance->count < 1210) return false;
    memset(instance->paths, 0xff, sizeof(instance->paths));
    for(int delta = -2; delta <= 2; delta++) {
        NeroIntroIIPath* path = &instance->paths[0][INTRO_PATH_CENTER + delta];
        path->cost = delta < 0 ? -delta : delta;
        path->ambiguous = false;
        memset(path->symbols, 0, sizeof(path->symbols));
    }
    for(unsigned n = 0; n < NERO_INTRO_II_SYMBOLS; n++) {
        const unsigned alphabet_size = (n + 1 < NERO_INTRO_II_SYMBOLS) ? 64u : 16u;
        NeroIntroIIPath* previous = instance->paths[n & 1];
        NeroIntroIIPath* next = instance->paths[(n + 1) & 1];
        memset(next, 0xff, sizeof(instance->paths[0]));
        for(unsigned path_index = 0; path_index < NERO_INTRO_II_PATHS; path_index++) {
            if(previous[path_index].cost > INTRO_MAX_CORRECTIONS) continue;
            int delta = (int)path_index - INTRO_PATH_CENTER;
            int position = INTRO_SYNC_BITS + (int)(n * 65) + delta;
            const unsigned widths[] = {63, 62, 64};
            for(unsigned w = 0; w < 3; w++) {
                unsigned width = widths[w];
                int next_index = (int)path_index + (int)width - 63;
                if(next_index < 0 || next_index >= NERO_INTRO_II_PATHS) continue;
                if(position < 0 || position + (int)width + 2 > (int)instance->count) continue;
                uint8_t value;
                unsigned errors;
                bool ambiguous;
                if(!intro_match(
                       &instance->chips[position],
                       width,
                       alphabet_size,
                       &value,
                       &errors,
                       &ambiguous))
                    continue;
                uint8_t expected_sep0 = (value == INTRO_SYMBOL_INV_ZERO) ? 1u : 0u;
                unsigned sep_errors = (instance->chips[position + width] != expected_sep0) +
                                      !instance->chips[position + width + 1];
                unsigned cost = previous[path_index].cost + errors + sep_errors;
                if(cost > INTRO_MAX_CORRECTIONS) continue;
                NeroIntroIIPath* target = &next[next_index];
                if(cost < target->cost) {
                    *target = previous[path_index];
                    target->cost = (uint8_t)cost;
                    target->ambiguous |= ambiguous;
                    target->symbols[n] = value;
                } else if(cost == target->cost) {
                    if(memcmp(target->symbols, previous[path_index].symbols, n) ||
                       target->symbols[n] != value || ambiguous)
                        target->ambiguous = true;
                }
            }
        }
    }
    NeroIntroIIPath* paths = instance->paths[NERO_INTRO_II_SYMBOLS & 1];
    NeroIntroIIPath* best = NULL;
    for(unsigned i = 0; i < NERO_INTRO_II_PATHS; i++) {
        if(paths[i].cost > INTRO_MAX_CORRECTIONS) continue;
        if(!best || paths[i].cost < best->cost) {
            best = &paths[i];
        } else if(
            paths[i].cost == best->cost &&
            memcmp(paths[i].symbols, best->symbols, NERO_INTRO_II_SYMBOLS)) {
            best->ambiguous = true;
        }
    }
    if(!best || best->ambiguous) return false;
    memcpy(frame->symbols, best->symbols, sizeof(frame->symbols));
    frame->corrections = best->cost;
    frame->ambiguous = false;
    return true;
}

void nero_intro_ii_code_reset(NeroIntroIICode* instance) {
    instance->sync = 0;
    instance->sync_count = 0;
    instance->count = 0;
    instance->prev_duration = 0;
    instance->prev_level = false;
    instance->bias = 0;
}

/* Track OOK slicer duty-cycle asymmetry from 1+1 chip (mark+space, ~250us) pairs, where
 * opposite edge shifts cancel in the sum and isolate 2 * bias in the difference. */
static void intro_update_bias(NeroIntroIICode* instance, bool level, uint32_t duration) {
    if(instance->prev_duration && instance->prev_level != level) {
        uint32_t pair_sum = (uint32_t)instance->prev_duration + duration;
        if(pair_sum >= 195 && pair_sum <= 305) {
            int mark = level ? (int)duration : (int)instance->prev_duration;
            int space = level ? (int)instance->prev_duration : (int)duration;
            int sample = (mark - space) / 2;
            if(sample > INTRO_BIAS_MAX_US) sample = INTRO_BIAS_MAX_US;
            if(sample < -INTRO_BIAS_MAX_US) sample = -INTRO_BIAS_MAX_US;
            int delta = sample - (int)instance->bias;
            instance->bias =
                (int8_t)((int)instance->bias + (delta >= 0 ? delta + 4 : delta - 4) / 8);
        }
    }
    instance->prev_duration = (uint16_t)duration;
    instance->prev_level = level;
}

bool nero_intro_ii_code_feed(
    NeroIntroIICode* instance,
    bool level,
    uint32_t duration,
    NeroIntroIIFrame* frame) {
    if(duration > INTRO_GAP_US) {
        bool found = false;
        if(instance->count) {
            /* The last separator chip can merge with an idle run of the same level. */
            if(instance->count + 2 <= NERO_INTRO_II_MAX_CHIPS) {
                instance->chips[instance->count++] = level;
                instance->chips[instance->count++] = level;
            }
            found = intro_finish(instance, frame);
        }
        int8_t saved_bias = (duration > INTRO_LONG_IDLE_US) ? (int8_t)(instance->bias / 2) :
                                                              instance->bias;
        nero_intro_ii_code_reset(instance);
        instance->bias = saved_bias;
        /* A long idle can include the first sync chip of the same polarity. */
        instance->sync = level ? UINT64_MAX : 0;
        instance->sync_count = 64;
        return found;
    }

    intro_update_bias(instance, level, duration);

    int adjusted = (int)duration + (level ? -(int)instance->bias : (int)instance->bias);
    unsigned count = adjusted > 0 ? (unsigned)((adjusted + INTRO_CHIP_US / 2) / INTRO_CHIP_US) :
                                    1u;
    if(!count) count = 1u;

    for(unsigned i = 0; i < count; i++) {
        instance->sync = (instance->sync << 1) | (uint64_t)level;
        if(instance->sync_count < 64) instance->sync_count++;

        if(instance->count) {
            /* Re-anchor on the tail of the 255-chip sync so earlier sync drift does not carry
             * into symbol 0. */
            if(instance->count < 280 && instance->sync_count == 64 &&
               intro_popcount64(instance->sync ^ INTRO_SYNC_BLOCK_D) <= 1) {
                instance->count = INTRO_SYNC_BITS;
                continue;
            }
            instance->chips[instance->count++] = level;
            if(instance->count == NERO_INTRO_II_MAX_CHIPS) {
                bool found = intro_finish(instance, frame);
                instance->count = 0;
                if(found) return true;
            }
        } else if(instance->sync_count == 64) {
            if(intro_popcount64(instance->sync ^ INTRO_SYNC_BLOCK_A) <= 2) {
                instance->count = 68;
            } else if(intro_popcount64(instance->sync ^ INTRO_SYNC_BLOCK_B) <= 2) {
                instance->count = 131;
            } else if(intro_popcount64(instance->sync ^ INTRO_SYNC_BLOCK_C) <= 2) {
                instance->count = 192;
            } else if(intro_popcount64(instance->sync ^ INTRO_SYNC_BLOCK_D) <= 2) {
                instance->count = INTRO_SYNC_BITS;
            }
        }
    }
    return false;
}
