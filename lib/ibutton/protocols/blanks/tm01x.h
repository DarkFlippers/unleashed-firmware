#pragma once

#include "blank.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Lay out a Cyfral or Metakom code in the ROM image a TM01x blank is written with.
 *
 * The frame is 36 bits: a 4-bit prefix followed by the 32 code bits, most significant bit first.
 * The remaining bits are not programmed and stay zero.
 *
 * @param      type  iButtonBlankKeyTypeCyfral or iButtonBlankKeyTypeMetakom
 * @param      data  The code, in the form iButtonBlankKeyType gives
 */
void tm01x_make_image(
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE],
    iButtonBlankKeyType type,
    const uint8_t* data);

#ifdef __cplusplus
}
#endif
