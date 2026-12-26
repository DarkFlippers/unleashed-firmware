#pragma once

#include <furi.h>
#include <mjs_core_public.h>
#include <mjs_ffi_public.h>
#include <mjs_exec_public.h>
#include <mjs_object_public.h>
#include <mjs_string_public.h>
#include <mjs_array_public.h>
#include <mjs_util_public.h>
#include <mjs_primitive_public.h>
#include <mjs_array_buf_public.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INST_PROP_NAME "_"

typedef enum {
    ThreadEventStop = (1 << 0),
    ThreadEventCustomDataRx = (1 << 1),
} WorkerEventFlags;

bool js_delay_with_flags(struct mjs* mjs, uint32_t time);

void js_flags_set(struct mjs* mjs, uint32_t flags);

uint32_t js_flags_wait(struct mjs* mjs, uint32_t flags, uint32_t timeout);

/**
 * Hardware that modules share. A second user of the same timer or DMA channel
 * crashes the device, a second user of a bus that is held hangs the script.
 */
typedef enum {
    JsHardwareTim1 = (1 << 0),
    JsHardwareTim2 = (1 << 1),
    JsHardwareDma2Ch1 = (1 << 2),
    JsHardwareRfid = (1 << 3), /**< Pins shared by RFID, iButton and NFC */
    JsHardware5V = (1 << 4),
    JsHardwareSpi = (1 << 5), /**< Bus of NFC, radios and external pins, if held between calls */
    JsHardwareRadio = (1 << 6), /**< A Sub-GHz radio, each call to it needs that bus */
} JsHardware;

/**
 * @brief Checks that none of `hardware` is in use
 * @returns `false` with the JS error set if some of it is
 */
bool js_hardware_check(struct mjs* mjs, uint8_t hardware);

/**
 * @brief Marks `hardware` as in use after the current function returns
 * @param release What the script has to call to free it, shown in the error of
 *                `js_hardware_check`. NULL if it is free again
 */
void js_hardware_set(struct mjs* mjs, uint8_t hardware, const char* release);

#ifdef __cplusplus
}
#endif
