#include "rw057cm.h"
#include "rw1990.h"

#include <furi.h>
#include <furi_hal_ibutton.h>
#include <one_wire/maxim_crc.h>
#include <string.h>

#define TAG "RW057CM"

/*
 * An RW057CM is a universal blank: written as an RW1990.1, it sends the Cyfral or Metakom code its
 * ROM lays out, see rw057cm_make_rom().
 *
 * After a power-up it sends its code and ignores 1-Wire, unless the line is held low for 100-150 ms
 * ending 300-350 ms after the power-up, then reset from within ~5 ms of the release: it answers the
 * 3rd reset (measured on a Flipper). After a write it sends no code until it is powered off; then
 * it sends the new one.
 *
 * A write power-cycles and wakes the blank (~1.1 s), writes the ROM as an RW1990.1 unless the blank
 * already holds it, and power-cycles it again (~0.75 s). The long lows drive the iButton pin
 * directly, so host must be started on that pin; they are waited out unmasked.
 */

// The family code of the DS1990 it is written as
#define RW057CM_FAMILY 0x01

// The DUBL 057-2.1's power-off. A woken blank restarts after 300 ms too; a written one rides out
// 200 ms on its capacitor.
#define RW057CM_POWER_OFF_MS  751
// It wakes if a 100-150 ms low ends 300-350 ms after its power-up, and not at 275 or 375 ms.
// Earlier, resets only meet its code; later, it ignores the low. Together they end at 325 ms.
#define RW057CM_WAKE_AFTER_MS 200
#define RW057CM_WAKE_LOW_MS   125
// With this gap it answers the 3rd reset, ~6 ms after the release, but keeps sending its code if
// the 1st comes later than ~5 ms
#define RW057CM_WAKE_GAP_US   1500
#define RW057CM_WAKE_RESETS   8

// OneWireHost cannot hold the line low for milliseconds, so the long lows drive the iButton pin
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

// Spares a retry the rewrite. A woken RW057CM reads its CRC back as FF, and sends its code whatever
// CRC it stores; a plain RW1990.1 that took this ROM on an earlier pass reads it back whole.
static bool rw057cm_holds(OneWireHost* host, const uint8_t* rom) {
    uint8_t held[IBUTTON_BLANK_ROM_SIZE];
    if(!rw1990_read_rom(host, held, sizeof(held))) return false;

    const size_t crc_at = IBUTTON_BLANK_ROM_SIZE - 1;
    return memcmp(held, rom, crc_at) == 0 && (held[crc_at] == rom[crc_at] || held[crc_at] == 0xFF);
}

void rw057cm_make_rom(
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE],
    iButtonBlankKeyType type,
    const uint8_t* code) {
    memset(rom, 0, IBUTTON_BLANK_ROM_SIZE);
    rom[0] = RW057CM_FAMILY;

    if(type == iButtonBlankKeyTypeCyfral) {
        memcpy(&rom[1], code, 2);
        rom[3] = 0x01;
    } else {
        furi_check(type == iButtonBlankKeyTypeMetakom);
        memcpy(&rom[1], code, 4);
    }

    rom[IBUTTON_BLANK_ROM_SIZE - 1] = maxim_crc8(rom, IBUTTON_BLANK_ROM_SIZE - 1, MAXIM_CRC8_INIT);
}

static bool rw057cm_write(
    OneWireHost* host,
    iButtonBlankKeyType type,
    const uint8_t* code,
    const iButtonWriteTargetContext* write_ctx) {
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];
    rw057cm_make_rom(rom, type, code);

    if(!rw057cm_wake(host)) return false;
    if(write_ctx->abort_cb && write_ctx->abort_cb(write_ctx->context)) return false;

    if(!rw057cm_holds(host, rom) &&
       !rw1990_write_v1(host, rom, sizeof(rom), write_ctx->abort_cb, write_ctx->context)) {
        FURI_LOG_I(TAG, "Woken, but the write failed");
        return false;
    }

    rw057cm_power_cycle();

    return true;
}

static bool rw057cm_write_cyfral(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    return rw057cm_write(host, iButtonBlankKeyTypeCyfral, data, write_ctx);
}

static bool rw057cm_write_metakom(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    return rw057cm_write(host, iButtonBlankKeyTypeMetakom, data, write_ctx);
}

const iButtonBlank ibutton_blank_rw057cm = {
    .name = "RW057CM",
    // A plain RW1990.1 on the reader gets recoded with the key's Dallas ROM, and the write still
    // reports failure
    .enabled_by_default = true,
    // Any blank that takes an RW1990.1 write takes the ROM, but only this one then sends the code
    .confirm_by_code = true,
    .write =
        {
            [iButtonBlankKeyTypeCyfral] = rw057cm_write_cyfral,
            [iButtonBlankKeyTypeMetakom] = rw057cm_write_metakom,
        },
};
