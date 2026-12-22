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
 * After a power-up it sends its code and ignores 1-Wire, but reset non-stop from the power-up it
 * comes to answer as a Dallas key. When varies too much to time, even on one blank: 0.2-0.9 s on
 * the four measured. An RW23 never woke on a Flipper, though a DUBL 057-2.1 writes it with the same
 * commands. After a write a blank sends no code until it is powered off; then it sends the new one.
 *
 * A write power-cycles and wakes the blank (~1-1.7 s, ~2.3 s if it fails), writes the ROM as an
 * RW1990.1 unless the blank already holds it, and power-cycles it again (~0.75 s). The power cycles
 * drive the iButton pin directly, so host must be started on that pin.
 */

// The family code of the DS1990 it is written as
#define RW057CM_FAMILY 0x01

// The DUBL 057-2.1's power-off. A woken blank restarts after 300 ms too; a written one rides out
// 200 ms on its capacitor.
#define RW057CM_POWER_OFF_MS    751
// The slowest answer measured came 0.89 s after the power-up
#define RW057CM_WAKE_TIMEOUT_MS 1500

// Drives the pin itself: OneWireHost has no such long low. False if the write was aborted.
static bool rw057cm_power_cycle(const iButtonWriteTargetContext* write_ctx) {
    furi_hal_ibutton_pin_write(false);
    const bool completed = ibutton_blank_write_delay(write_ctx, RW057CM_POWER_OFF_MS);
    furi_hal_ibutton_pin_write(true);

    return completed;
}

// True once a steady ROM is read, left in held. False on a timeout or an abort.
static bool rw057cm_wake(
    OneWireHost* host,
    uint8_t held[IBUTTON_BLANK_ROM_SIZE],
    const iButtonWriteTargetContext* write_ctx) {
    onewire_host_set_timings_default(host);

    if(!rw057cm_power_cycle(write_ctx)) return false;

    bool answered = false;
    const uint32_t start = furi_get_tick();

    do {
        furi_delay_ms(1);

        bool awake = false;
        if(rw1990_read_rom(host, held, IBUTTON_BLANK_ROM_SIZE)) {
            answered = true;

            // Its code can fake a presence pulse, but hardly the same ROM twice. All bytes alike is
            // an idle or a stuck line.
            uint8_t again[IBUTTON_BLANK_ROM_SIZE];
            awake = memcmp(held, &held[1], IBUTTON_BLANK_ROM_SIZE - 1) != 0 &&
                    rw1990_read_rom(host, again, sizeof(again)) &&
                    memcmp(held, again, sizeof(again)) == 0;
        }

        if(ibutton_blank_write_aborted(write_ctx)) return false;
        if(awake) return true;
    } while(furi_get_tick() - start < furi_ms_to_ticks(RW057CM_WAKE_TIMEOUT_MS));

    // Its code alone can get here, so the last read tells the cases apart
    if(answered) {
        FURI_LOG_I(
            TAG,
            "Not woken: presence seen, last read %02X %02X .. %02X",
            held[0],
            held[1],
            held[7]);
    }

    return false;
}

// Spares a retry the rewrite. A woken RW057CM reads its CRC back as FF, and sends its code whatever
// CRC it stores; a plain RW1990.1 that took this ROM on an earlier pass reads it back whole.
static bool rw057cm_holds(const uint8_t* held, const uint8_t* rom) {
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

    uint8_t held[IBUTTON_BLANK_ROM_SIZE];
    if(!rw057cm_wake(host, held, write_ctx)) return iButtonBlankWriteFailed;

    if(!rw057cm_holds(held, rom)) {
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
