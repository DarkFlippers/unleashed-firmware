#pragma once

#include "blank.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Lay out a Cyfral or Metakom code as the DS1990 ROM that makes an RW057CM send it.
 *
 * Sniffed from a DUBL 057-2.1 and a TMD-5S, which both lay a Cyfral code out as
 * {01, c0, c1, 01, 00, 00, 00, CRC} and a Metakom one as {01, m0, m1, m2, m3, 00, 00, CRC}.
 *
 * @param      type  iButtonBlankKeyTypeCyfral or iButtonBlankKeyTypeMetakom
 * @param      code  In the form iButtonBlankKeyType gives
 */
void rw057cm_make_rom(
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE],
    iButtonBlankKeyType type,
    const uint8_t* code);

#ifdef __cplusplus
}
#endif
