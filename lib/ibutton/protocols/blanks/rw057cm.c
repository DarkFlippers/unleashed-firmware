#include "rw057cm.h"

#include <furi.h>
#include <furi_hal_ibutton.h>
#include <one_wire/maxim_crc.h>
#include <string.h>

#include "rw1990.h"

#define TAG "RW057CM"

#define RW057CM_CMD_READ_ROM 0x33

// The family code of the DS1990 it is written as
#define RW057CM_FAMILY 0x01

// The DUBL 057-2.1's power-off; 300 ms restarts the blank too, 200 ms it rides out on its capacitor
#define RW057CM_POWER_OFF_MS  751
// It wakes if a 100-150 ms low ends 300-350 ms after its power-up, and not at 275 or 375 ms.
// Earlier, resets only meet its code; later, it ignores the low. Together they end at 325 ms.
#define RW057CM_WAKE_AFTER_MS 200
#define RW057CM_WAKE_LOW_MS   125
// With this gap it answers the 3rd reset, ~6 ms after the release, but keeps sending its code if
// the 1st comes later than ~5 ms
#define RW057CM_WAKE_GAP_US   1500
#define RW057CM_WAKE_RESETS   8

static void rw057cm_rom_seal(uint8_t rom[RW057CM_ROM_SIZE], const uint8_t* layout, size_t size) {
    furi_check(size == RW057CM_ROM_SIZE - 1);

    memcpy(rom, layout, size);
    rom[RW057CM_ROM_SIZE - 1] = maxim_crc8(rom, size, MAXIM_CRC8_INIT);
}

void rw057cm_rom_from_cyfral(uint8_t rom[RW057CM_ROM_SIZE], const uint8_t* code) {
    furi_check(rom);
    furi_check(code);

    const uint8_t layout[] = {RW057CM_FAMILY, code[0], code[1], 0x01, 0x00, 0x00, 0x00};
    rw057cm_rom_seal(rom, layout, sizeof(layout));
}

void rw057cm_rom_from_metakom(uint8_t rom[RW057CM_ROM_SIZE], const uint8_t* code) {
    furi_check(rom);
    furi_check(code);

    const uint8_t layout[] = {RW057CM_FAMILY, code[0], code[1], code[2], code[3], 0x00, 0x00};
    rw057cm_rom_seal(rom, layout, sizeof(layout));
}

// OneWireHost cannot hold the line low for milliseconds, so the long lows drive its pin directly
static void rw057cm_power_cycle(void) {
    furi_hal_ibutton_pin_write(false);
    furi_delay_ms(RW057CM_POWER_OFF_MS);
    furi_hal_ibutton_pin_write(true);
}

static bool rw057cm_wake(OneWireHost* host) {
    onewire_host_set_timings_default(host);

    // The window is timed from its power-up
    rw057cm_power_cycle();
    furi_delay_ms(RW057CM_WAKE_AFTER_MS);

    furi_hal_ibutton_pin_write(false);
    furi_delay_ms(RW057CM_WAKE_LOW_MS);

    bool present = false;

    // Released under the mask, so nothing delays the 1st reset past ~5 ms
    FURI_CRITICAL_ENTER();
    furi_hal_ibutton_pin_write(true);
    for(size_t i = 0; i < RW057CM_WAKE_RESETS && !present; i++) {
        furi_delay_us(RW057CM_WAKE_GAP_US);
        present = onewire_host_reset(host);
    }
    FURI_CRITICAL_EXIT();

    return present;
}

// Spares a retry the rewrite. A woken RW057CM reads its CRC back as FF; a plain RW1990.1 that
// took this ROM on an earlier pass reads it back whole.
static bool rw057cm_holds(OneWireHost* host, const uint8_t* rom) {
    uint8_t held[RW057CM_ROM_SIZE];

    FURI_CRITICAL_ENTER();
    const bool present = onewire_host_reset(host);
    if(present) {
        onewire_host_write(host, RW057CM_CMD_READ_ROM);
        onewire_host_read_bytes(host, held, sizeof(held));
    }
    FURI_CRITICAL_EXIT();

    const size_t crc_at = RW057CM_ROM_SIZE - 1;
    return present && memcmp(held, rom, crc_at) == 0 &&
           (held[crc_at] == rom[crc_at] || held[crc_at] == 0xFF);
}

bool rw057cm_write(
    OneWireHost* host,
    const uint8_t* rom,
    size_t rom_size,
    const iButtonWriteTargetContext* write_ctx) {
    furi_check(host);
    furi_check(rom);
    furi_check(rom_size == RW057CM_ROM_SIZE);
    furi_check(write_ctx);

    if(!rw057cm_wake(host)) return false;
    if(write_ctx->abort_cb && write_ctx->abort_cb(write_ctx->context)) return false;

    if(!rw057cm_holds(host, rom) &&
       !rw1990_write_v1(host, rom, rom_size, write_ctx->abort_cb, write_ctx->context)) {
        FURI_LOG_I(TAG, "Woken, but the write failed");
        return false;
    }

    rw057cm_power_cycle();

    return true;
}
