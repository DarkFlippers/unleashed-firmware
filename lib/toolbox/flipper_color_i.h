#pragma once

#include "flipper_color.h"

/** Load the persisted override after storage is initialized, before Bluetooth advertises. */
void flipper_color_load(void);

/** Color reported to companion apps; the HAL hardware color remains unchanged. */
FuriHalVersionColor flipper_color_get_reported(void);
