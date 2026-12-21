#include "rw057cm.h"

#include <furi.h>
#include <furi_hal_ibutton.h>
#include <one_wire/maxim_crc.h>
#include <string.h>

#include "rw1990.h"

#define RW057CM_CMD_READ_ROM 0x33

// The family code of the DS1990 it is written as
#define RW057CM_FAMILY 0x01

// The DUBL 057-2.1's. 300 ms restarts the blank too; it rides out 200 ms on its capacitor.
#define RW057CM_POWER_OFF_MS  751
// It wakes if a 100-150 ms low ends 300-350 ms after its power-up, and not at 275 or 375 ms.
// Earlier, resets only meet its code; later, it ignores the low.
#define RW057CM_WAKE_AFTER_MS 200
#define RW057CM_WAKE_LOW_MS   125
// It answers the 3rd reset, ~6 ms after the release, and keeps sending its code if the first
// one comes later than ~5 ms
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

// OneWireHost has no call that holds the line low, so these drive the pin it runs on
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

    FURI_CRITICAL_ENTER();
    furi_hal_ibutton_pin_write(true);
    for(size_t i = 0; i < RW057CM_WAKE_RESETS && !present; i++) {
        furi_delay_us(RW057CM_WAKE_GAP_US);
        present = onewire_host_reset(host);
    }
    FURI_CRITICAL_EXIT();

    return present;
}

// A woken RW057CM reads back with FF for its CRC, so a match is a Dallas blank that is not one
// and already took this ROM: without the check every retry would write it again.
static bool rw057cm_holds(OneWireHost* host, const uint8_t* rom) {
    uint8_t held[RW057CM_ROM_SIZE];

    FURI_CRITICAL_ENTER();
    const bool present = onewire_host_reset(host);
    if(present) {
        onewire_host_write(host, RW057CM_CMD_READ_ROM);
        onewire_host_read_bytes(host, held, sizeof(held));
    }
    FURI_CRITICAL_EXIT();

    return present && memcmp(held, rom, sizeof(held)) == 0;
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

    if(!rw057cm_holds(host, rom) &&
       !rw1990_write_v1(host, rom, rom_size, write_ctx->abort_cb, write_ctx->context)) {
        return false;
    }

    rw057cm_power_cycle();

    return true;
}
