#pragma once

#include <stdbool.h>
#include <furi_hal_version.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Get the configured shell color. Unknown means use the factory color. */
FuriHalVersionColor flipper_color_get_override(void);

/** Save and apply the shell color. Unknown restores the factory color. */
bool flipper_color_set_override(FuriHalVersionColor color);

#ifdef __cplusplus
}
#endif
