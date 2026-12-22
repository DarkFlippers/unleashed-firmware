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
 * After a power-up it sends its code and ignores 1-Wire, but answers as a Dallas key once resets
 * have kept coming since the power-up for long enough: 0.2-0.9 s on the four blanks measured. That
 * depends on the chip inside, which the name does not tell. An RW23, written the same way by a
 * DUBL 057-2.1, never answered a Flipper. After a write a blank sends no code until it is powered
 * off; then it sends the new one.
 *
 * A write power-cycles and wakes the blank (~1-1.7 s), writes the ROM as an RW1990.1 unless the
 * blank already holds it, and power-cycles it again (~0.75 s). The long lows drive the iButton pin
 * directly, so host must be started on that pin; they are waited out unmasked.
 */

// The family code of the DS1990 it is written as
#define RW057CM_FAMILY 0x01

// The DUBL 057-2.1's power-off. A woken blank restarts after 300 ms too; a written one rides out
// 200 ms on its capacitor.
#define RW057CM_POWER_OFF_MS    751
// The slowest answer measured came 0.89 s after the power-up
#define RW057CM_WAKE_TIMEOUT_MS 1500

// OneWireHost cannot hold the line low for milliseconds, so the long lows drive the iButton pin
// False if the write was aborted meanwhile: this is most of an attempt, so it polls
static bool rw057cm_power_cycle(const iButtonWriteTargetContext* write_ctx) {
    furi_hal_ibutton_pin_write(false);
    const bool completed = ibutton_blank_write_delay(write_ctx, RW057CM_POWER_OFF_MS);
    furi_hal_ibutton_pin_write(true);

    return completed;
}

static bool rw057cm_wake(OneWireHost* host, const iButtonWriteTargetContext* write_ctx) {
    onewire_host_set_timings_default(host);

    if(!rw057cm_power_cycle(write_ctx)) return false;

    const uint32_t start = furi_get_tick();

    do {
        furi_delay_ms(1);

        // Its code can pass for a presence pulse, but hardly for the same ROM twice
        uint8_t rom[IBUTTON_BLANK_ROM_SIZE];
        if(rw1990_read_rom_steady(host, rom, sizeof(rom)) && rom[0] != 0x00 && rom[0] != 0xFF) {
            return true;
        }

        if(ibutton_blank_write_aborted(write_ctx)) return false;
    } while(furi_get_tick() - start < furi_ms_to_ticks(RW057CM_WAKE_TIMEOUT_MS));

    return false;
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

static iButtonBlankWriteResult rw057cm_write(
    OneWireHost* host,
    iButtonBlankKeyType type,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];
    rw057cm_make_rom(rom, type, data);

    if(!rw057cm_wake(host, write_ctx)) return iButtonBlankWriteFailed;
    if(ibutton_blank_write_aborted(write_ctx)) return iButtonBlankWriteFailed;

    if(!rw057cm_holds(host, rom)) {
        const iButtonBlankWriteResult result =
            rw1990_write_v1(host, iButtonBlankKeyTypeDallas, rom, write_ctx);
        if(result != iButtonBlankWriteDone) {
            FURI_LOG_I(TAG, "Woken, but not written");
            return result;
        }
    }

    return rw057cm_power_cycle(write_ctx) ? iButtonBlankWriteDone : iButtonBlankWriteFailed;
}

const iButtonBlank ibutton_blank_rw057cm = {
    .name = "RW057CM",
    // On despite its cost: a plain RW1990.1 on the reader takes this ROM in place of its own, and
    // the write still reports failure
    .enabled_by_default = true,
    // Any blank that takes an RW1990.1 write takes the ROM, but only this one then sends the code
    .confirm_by_code = true,
    .write =
        {
            [iButtonBlankKeyTypeCyfral] = rw057cm_write,
            [iButtonBlankKeyTypeMetakom] = rw057cm_write,
        },
};
