/** @file ibutton_extra_plugin.h
 *
 * ABI between the app and the Extra Actions plugin (ibutton_extra.fal).
 *
 * Extra actions are rarely used, so their code is loaded on demand instead of sitting in the
 * app image. The app owns the screens and the polling; the plugin only drives the blank.
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define IBUTTON_EXTRA_PLUGIN_APP_ID "IButtonExtraPlugin"

/** Plugin ABI version: bump it whenever anything below changes. */
#define IBUTTON_EXTRA_PLUGIN_API_VERSION 1

typedef enum {
    iButtonTm01xEraseResultNoKey, /**< Nothing on the contacts yet */
    iButtonTm01xEraseResultNotLocked, /**< The key answers 1-Wire: nothing to erase */
    iButtonTm01xEraseResultErased, /**< Cyfral and Metakom flags read back cleared */
    iButtonTm01xEraseResultFailed, /**< A Cyfral or Metakom key that did not switch back */
} iButtonTm01xEraseResult;

typedef struct {
    /** One erase attempt on whatever touches the contacts. Blocks for up to about 200 ms. */
    iButtonTm01xEraseResult (*tm01x_erase)(void);
} iButtonExtraPlugin;

#ifdef __cplusplus
}
#endif
