#pragma once

#include "protocol_misc_base.h"

extern const iButtonProtocolMiscBase ibutton_protocol_misc_cyfral;

/** Encode a key into the 32 code bits the device sends, least significant bit first. */
uint32_t protocol_cyfral_encode(uint16_t data);
