#include "rw1990.h"
#include "blank.h"

#include <furi.h>
#include <bit_lib/bit_lib.h>
#include <string.h>

#define TAG "RW1990"

#define RW1990_1_CMD_WRITE_RECORD_FLAG 0xD1
#define RW1990_1_CMD_READ_RECORD_FLAG  0xB5
#define RW1990_1_CMD_WRITE_ROM         0xD5

#define RW1990_2_CMD_WRITE_RECORD_FLAG 0x1D
#define RW1990_2_CMD_READ_RECORD_FLAG  0x1E
#define RW1990_2_CMD_WRITE_ROM         0xD5

#define DS1990_CMD_READ_ROM 0x33

#define RW1990_ROM_SIZE_MAX 8U

#define RW1990_UNLOCK_US      5000
#define RW1990_BIT_PROGRAM_US 5000
#define RW1990_LOCK_US        10000

// The low-power write, measured on one blank that resets during the standard one
#define RW1990_LOW_POWER_REST_MS     25 // after a changed bit or a reset; 15 ms left more bits
#define RW1990_LOW_POWER_KEPT_BIT_US 1000 // 1 ms was enough after a bit the blank already holds
#define RW1990_LOW_POWER_WATCH_US    200 // its reset pulse: low 41-49 us after release, ~138 us
#define RW1990_LOW_POWER_PASSES_MAX  32 // a 50-bit rewrite took 6-18
#define RW1990_LOW_POWER_STALLED_MAX 8 // 2x the worst seen: one bit took 4 passes

typedef void (*Rw1990Transaction)(OneWireHost* host);

static void rw1990_write_byte(OneWireHost* host, uint8_t value) {
    for(uint8_t bitMask = 0x01; bitMask; bitMask <<= 1) {
        onewire_host_write_bit(host, (bool)(bitMask & value));
        furi_delay_us(RW1990_BIT_PROGRAM_US);
    }
}

// False if the blank pulled the bus low within watch_us: it reset and left write mode
static bool rw1990_v1_write_bit_watched(OneWireHost* host, bool bit, uint32_t watch_us) {
    FURI_CRITICAL_ENTER();

    // RW1990.1 takes bits inverted and reads them back plain
    onewire_host_write_bit(host, !bit);
    const bool blank_reset = onewire_host_wait_for_low(host, watch_us);

    FURI_CRITICAL_EXIT();

    return !blank_reset;
}

bool rw1990_read_rom(OneWireHost* host, uint8_t* rom, size_t size) {
    furi_check(size <= RW1990_ROM_SIZE_MAX);

    FURI_CRITICAL_ENTER();

    const bool present = onewire_host_reset(host);
    if(present) {
        onewire_host_write(host, DS1990_CMD_READ_ROM);
        onewire_host_read_bytes(host, rom, size);
    }

    FURI_CRITICAL_EXIT();

    return present;
}

static bool rw1990_read_and_compare(OneWireHost* host, const uint8_t* data, size_t data_size) {
    uint8_t rom[RW1990_ROM_SIZE_MAX];

    return rw1990_read_rom(host, rom, data_size) && memcmp(rom, data, data_size) == 0;
}

static void rw1990_v1_unlock(OneWireHost* host) {
    onewire_host_reset(host);
    onewire_host_write(host, RW1990_1_CMD_WRITE_RECORD_FLAG);
    furi_delay_us(10);

    onewire_host_write_bit(host, false);
}

static void rw1990_v1_open_rom_write(OneWireHost* host) {
    onewire_host_reset(host);
    onewire_host_write(host, RW1990_1_CMD_WRITE_ROM);
}

static void rw1990_v1_lock(OneWireHost* host) {
    onewire_host_write(host, RW1990_1_CMD_WRITE_RECORD_FLAG);

    onewire_host_write_bit(host, true);
}

// False if the blank reset mid-write, before the lock
static bool rw1990_write_v1_standard(OneWireHost* host, const uint8_t* data, size_t data_size) {
    onewire_host_set_timings_default(host);

    rw1990_v1_unlock(host);
    furi_delay_us(RW1990_UNLOCK_US);

    rw1990_v1_open_rom_write(host);

    for(size_t i = 0; i < data_size; ++i) {
        for(uint8_t mask = 0x01; mask; mask <<= 1) {
            if(!rw1990_v1_write_bit_watched(host, data[i] & mask, RW1990_BIT_PROGRAM_US)) {
                return false;
            }
        }
        furi_delay_us(30000);
    }

    rw1990_v1_lock(host);
    furi_delay_us(RW1990_LOCK_US);

    return true;
}

// Slots are timed to the microsecond, so each transaction masks the scheduler, but only that long
static void rw1990_masked(OneWireHost* host, Rw1990Transaction transaction) {
    FURI_CRITICAL_ENTER();
    transaction(host);
    FURI_CRITICAL_EXIT();
}

static size_t rw1990_bits_to_change(const uint8_t* rom, const uint8_t* data, size_t size) {
    size_t bits = 0;

    for(size_t i = 0; i < size; ++i) {
        bits += bit_lib_get_bit_count(rom[i] ^ data[i]);
    }

    return bits;
}

static bool rw1990_aborted(Rw1990AbortCallback abort_cb, void* context) {
    return abort_cb && abort_cb(context);
}

// The blank takes every bit in order; only those `rom` lacks get the long rest.
// False if the blank reset or the write was aborted before the lock.
static bool rw1990_low_power_pass(
    OneWireHost* host,
    const uint8_t* data,
    const uint8_t* rom,
    size_t data_size,
    Rw1990AbortCallback abort_cb,
    void* context) {
    rw1990_masked(host, rw1990_v1_unlock);
    furi_delay_ms(RW1990_UNLOCK_US / 1000);

    rw1990_masked(host, rw1990_v1_open_rom_write);

    for(size_t i = 0; i < data_size; ++i) {
        const uint8_t changed = data[i] ^ rom[i];

        for(uint8_t mask = 0x01; mask; mask <<= 1) {
            if(!rw1990_v1_write_bit_watched(host, data[i] & mask, RW1990_LOW_POWER_WATCH_US)) {
                return false;
            }

            if(changed & mask) {
                furi_delay_ms(RW1990_LOW_POWER_REST_MS);
            } else {
                furi_delay_us(RW1990_LOW_POWER_KEPT_BIT_US);
            }

            if(rw1990_aborted(abort_cb, context)) return false;
        }
    }

    rw1990_masked(host, rw1990_v1_lock);
    furi_delay_ms(RW1990_LOCK_US / 1000);

    return true;
}

// Some RW1990.1-compatible blanks draw more while programming a bit than the pull-up feeds
// them, and the bus is their only supply. A standard write-0 slot after a bit that changed
// browns them out: they reset mid-write. They tolerate a shorter write-0 slot and a rest after
// each changed bit, yet still leave bits unwritten, so this rewrites what differs pass after
// pass. The scheduler runs between transactions.
static bool rw1990_write_v1_low_power(
    OneWireHost* host,
    const uint8_t* data,
    size_t data_size,
    Rw1990AbortCallback abort_cb,
    void* context) {
    uint8_t rom[RW1990_ROM_SIZE_MAX];
    size_t left = SIZE_MAX;
    size_t fewest_left = SIZE_MAX;
    uint8_t stalled = 0;
    uint8_t pass = 0;
    bool blank_reset = true;

    onewire_host_set_timings_short_write_0(host);

    // Reads the blank before each pass and after the last, so the result is never a pass old
    for(;; ++pass) {
        // Let the blank recharge after a reset before reading it
        if(blank_reset) furi_delay_ms(RW1990_LOW_POWER_REST_MS);
        if(!rw1990_read_rom(host, rom, data_size)) break;

        left = rw1990_bits_to_change(rom, data, data_size);
        // Done even if the last pass reset before its lock: these blanks take the lock, sent
        // without a reset, as ROM data
        if(left == 0) break;
        if(pass >= RW1990_LOW_POWER_PASSES_MAX || rw1990_aborted(abort_cb, context)) break;

        if(left < fewest_left) {
            fewest_left = left;
            stalled = 0;
        } else if((pass == 1 && !blank_reset) || ++stalled >= RW1990_LOW_POWER_STALLED_MAX) {
            // A first pass that changed nothing without a reset: a key touched to the reader
            // mid-write faked the reset, so let the next blank type try
            break;
        }

        blank_reset = !rw1990_low_power_pass(host, data, rom, data_size, abort_cb, context);
    }

    onewire_host_set_timings_default(host);

    FURI_LOG_I(TAG, "Low-power write: %u passes, %d bits left", pass, (int)left);

    return left == 0;
}

bool rw1990_write_v1(
    OneWireHost* host,
    const uint8_t* data,
    size_t data_size,
    Rw1990AbortCallback abort_cb,
    void* context) {
    FURI_CRITICAL_ENTER();

    const bool written = rw1990_write_v1_standard(host, data, data_size);
    // TODO FL-3528: Better error handling
    const bool success = written && rw1990_read_and_compare(host, data, data_size);

    FURI_CRITICAL_EXIT();

    if(written) return success;

    return rw1990_write_v1_low_power(host, data, data_size, abort_cb, context);
}

static bool rw1990_write_v2(OneWireHost* host, const uint8_t* data, size_t data_size) {
    onewire_host_set_timings_default(host);

    // Unlock sequence
    onewire_host_reset(host);
    onewire_host_write(host, RW1990_2_CMD_WRITE_RECORD_FLAG);
    furi_delay_us(10);

    onewire_host_write_bit(host, true);
    furi_delay_us(RW1990_UNLOCK_US);

    // Write data
    onewire_host_reset(host);
    onewire_host_write(host, RW1990_2_CMD_WRITE_ROM);

    for(size_t i = 0; i < data_size; ++i) {
        rw1990_write_byte(host, data[i]);
        furi_delay_us(30000);
    }

    // Lock sequence
    onewire_host_write(host, RW1990_2_CMD_WRITE_RECORD_FLAG);

    onewire_host_write_bit(host, false);
    furi_delay_us(RW1990_LOCK_US);

    // TODO Fl-3528: Better error handling
    return rw1990_read_and_compare(host, data, data_size);
}

static bool rw1990_1_write_dallas(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    return rw1990_write_v1(
        host, data, IBUTTON_BLANK_ROM_SIZE, write_ctx->abort_cb, write_ctx->context);
}

static bool rw1990_2_write_dallas(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(write_ctx);

    FURI_CRITICAL_ENTER();
    const bool success = rw1990_write_v2(host, data, IBUTTON_BLANK_ROM_SIZE);
    FURI_CRITICAL_EXIT();

    return success;
}

const iButtonBlank ibutton_blank_rw1990_1 = {
    .name = "RW1990.1",
    .enabled_by_default = true,
    .write = {[iButtonBlankKeyTypeDallas] = rw1990_1_write_dallas},
};

const iButtonBlank ibutton_blank_rw1990_2 = {
    .name = "RW1990.2",
    .enabled_by_default = true,
    .write = {[iButtonBlankKeyTypeDallas] = rw1990_2_write_dallas},
};
