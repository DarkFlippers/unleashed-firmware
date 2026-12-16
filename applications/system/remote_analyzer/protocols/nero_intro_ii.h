/**
 * @file nero_intro_ii.h
 * @brief NERO Intro II remote, decoder only.
 *
 * Line code and detection originally by Alexey Ashurok (aotd1) in
 * DarkFlippers/unleashed-firmware PR #1190, refined against Intro 8501-1 captures.
 *
 * 434.42MHz OOK, a different line format from Nero Radio. ~125us chips: a 255-chip
 * synchronisation preamble followed by 15 symbols, each a 63-chip codeword plus a 2-chip
 * separator (`01`, or `11` after the phase-0 inverted codeword to cap low runs at 6 chips).
 *
 * Codewords come from a 64-ary bi-orthogonal CCSK alphabet: the 32 even cyclic phases (2*k)
 * of a degree-6 maximal-length sequence (b[n] = b[n-5] XOR b[n-6]) and their 32 complements.
 * Packing 6 bits per symbol LSB-first (bits 4..0 = k, bit 5 = inversion, top 2 bits of the
 * 15th symbol zero-padded) recovers the 88-bit (11-byte) encrypted rolling-code packet:
 * bytes 0..7 shown as Key and bytes 8..10 as Data.
 */
#pragma once

#include <lib/subghz/protocols/base.h>

#define SUBGHZ_PROTOCOL_NERO_INTRO_II_NAME "Nero Intro II"

extern const SubGhzProtocol ra_protocol_nero_intro_ii;
