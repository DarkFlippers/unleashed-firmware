// Line-code core for NERO Intro II, originally from DarkFlippers/unleashed-firmware PR #1190
// by Alexey Ashurok (aotd1), refined against Intro 8501-1 captures.
// Standalone C, no furi dependency.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define NERO_INTRO_II_SYMBOLS   15
#define NERO_INTRO_II_BITS      88
#define NERO_INTRO_II_BYTES     11
#define NERO_INTRO_II_MAX_CHIPS 1248
#define NERO_INTRO_II_PATHS     35

/* Demodulated 6-bit bi-orthogonal CCSK symbols (0..63 on symbols 0..13, 0..15 on symbol 14). */
typedef struct {
    uint8_t symbols[NERO_INTRO_II_SYMBOLS];
    uint8_t corrections;
    bool ambiguous;
} NeroIntroIIFrame;

typedef struct {
    uint8_t cost;
    bool ambiguous;
    uint8_t symbols[NERO_INTRO_II_SYMBOLS];
} NeroIntroIIPath;

/* Caller-owned workspace keeps the receive worker's stack bounded. */
typedef struct {
    uint64_t sync;
    uint16_t count;
    uint16_t prev_duration;
    int8_t bias;
    bool prev_level;
    uint8_t sync_count;
    uint8_t chips[NERO_INTRO_II_MAX_CHIPS];
    NeroIntroIIPath paths[2][NERO_INTRO_II_PATHS];
} NeroIntroIICode;

void nero_intro_ii_code_reset(NeroIntroIICode* instance);
bool nero_intro_ii_code_feed(
    NeroIntroIICode* instance,
    bool level,
    uint32_t duration,
    NeroIntroIIFrame* frame);
