#include "flipper_color_i.h"
#include "saved_struct.h"
#include <stdatomic.h>
#include <storage/storage.h>

#define FLIPPER_COLOR_PATH    INT_PATH(".flipper-color")
#define FLIPPER_COLOR_MAGIC   0xC7
#define FLIPPER_COLOR_VERSION 1

// Bluetooth and RPC read this value without accessing storage.
static _Atomic uint8_t color_override;

void flipper_color_load(void) {
    uint8_t color;
    const bool loaded = saved_struct_load(
        FLIPPER_COLOR_PATH, &color, sizeof(color), FLIPPER_COLOR_MAGIC, FLIPPER_COLOR_VERSION);
    atomic_store_explicit(
        &color_override,
        loaded && color <= FuriHalVersionColorTransparent ? color : FuriHalVersionColorUnknown,
        memory_order_relaxed);
}

FuriHalVersionColor flipper_color_get_override(void) {
    return atomic_load_explicit(&color_override, memory_order_relaxed);
}

FuriHalVersionColor flipper_color_get_reported(void) {
    const FuriHalVersionColor color = atomic_load_explicit(&color_override, memory_order_relaxed);
    return color == FuriHalVersionColorUnknown ? furi_hal_version_get_hw_color() : color;
}

bool flipper_color_set_override(FuriHalVersionColor color) {
    if((unsigned)color > FuriHalVersionColorTransparent) return false;

    const uint8_t value = color;
    const bool saved = saved_struct_save(
        FLIPPER_COLOR_PATH, &value, sizeof(value), FLIPPER_COLOR_MAGIC, FLIPPER_COLOR_VERSION);
    if(saved) atomic_store_explicit(&color_override, value, memory_order_relaxed);
    return saved;
}
