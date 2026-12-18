#pragma once

#include "iso14443_3a.h"

// SAK cascade bit (b3): set => UID not complete, continue to the next cascade level
#define ISO14443_3A_SAK_CASCADE_BIT (0x04U)
// Bits a CL1 SAK may carry: cascade, ISO14443-4 (0x20), ISO18092 (0x40)
#define ISO14443_3A_SAK_CL1_MASK    (0x64U)

// Cascade bit set, nothing outside the mask. Also rejects the stray byte read from apps
// built before Iso14443_3aData had sak_cl1
static inline bool iso14443_3a_sak_cl1_is_valid(uint8_t sak_cl1) {
    return (sak_cl1 & (ISO14443_3A_SAK_CASCADE_BIT | ~ISO14443_3A_SAK_CL1_MASK)) ==
           ISO14443_3A_SAK_CASCADE_BIT;
}
