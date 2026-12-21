#include "rw1990.h"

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

#define RW1990_UNLOCK_US      5000
#define RW1990_BIT_PROGRAM_US 5000
#define RW1990_LOCK_US        10000

// The low-power write, measured on one blank that resets during the standard one
#define RW1990_LOW_POWER_REST_MS     25 // after a changed bit or a reset; 15 ms left more bits
// Doubled up to the max while the blank is silent: ours answers after the first rest, but one
// user's (#1143) mostly did not. How long that one needs is not measured.
#define RW1990_LOW_POWER_REST_MAX_MS 200
#define RW1990_LOW_POWER_KEPT_BIT_US 1000 // 1 ms was enough after a bit the blank already holds
#define RW1990_LOW_POWER_WATCH_US    200 // its reset pulse: low 41-49 us after release, ~138 us
#define RW1990_LOW_POWER_PASSES_MAX  32 // a 50-bit rewrite took 6-18
#define RW1990_LOW_POWER_STALLED_MAX 8 // 2x the worst seen: one bit took 4 passes
// With this few bits left, a first pass that changes none does not rule the type out. A guess: our
// blank took about 3 in 10 bits a pass.
#define RW1990_LOW_POWER_FEW_BITS    8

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
    furi_check(size <= IBUTTON_BLANK_ROM_SIZE);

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
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];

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

// The blank takes every bit in order; only those `rom` lacks get the long rest.
// False if the blank reset or the write was aborted before the lock.
static bool rw1990_low_power_pass(
    OneWireHost* host,
    const uint8_t* data,
    const uint8_t* rom,
    size_t data_size,
    const iButtonWriteTargetContext* write_ctx) {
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

            if(ibutton_blank_write_aborted(write_ctx)) return false;
        }
    }

    rw1990_masked(host, rw1990_v1_lock);
    furi_delay_ms(RW1990_LOCK_US / 1000);

    return true;
}

// Bits lost to a bouncing contact read as 1 and could pass for progress, and a partly written ROM
// has no valid CRC to check, so two reads must agree
static bool rw1990_read_rom_steady(OneWireHost* host, uint8_t* rom, size_t size) {
    return rw1990_read_rom(host, rom, size) && rw1990_read_and_compare(host, rom, size);
}

// Read the ROM between passes. A blank that reset, or does not answer, gets growing rests to
// recharge; one that needed them counts as reset. False if it stays silent (~0.4 s), as a lifted
// one does, or the write was aborted.
static bool rw1990_low_power_read(
    OneWireHost* host,
    uint8_t* rom,
    size_t size,
    bool* blank_reset,
    const iButtonWriteTargetContext* write_ctx) {
    if(!*blank_reset && rw1990_read_rom_steady(host, rom, size)) return true;
    *blank_reset = true;

    for(uint32_t rest = RW1990_LOW_POWER_REST_MS; rest <= RW1990_LOW_POWER_REST_MAX_MS;
        rest *= 2) {
        if(!ibutton_blank_write_delay(write_ctx, rest)) return false;
        if(rw1990_read_rom_steady(host, rom, size)) return true;
    }

    return false;
}

// Some RW1990.1-compatible blanks draw more while programming a bit than the pull-up feeds
// them, and the bus is their only supply. A standard write-0 slot after a bit that changed
// browns them out: they reset mid-write. They tolerate a shorter write-0 slot and a rest after
// each changed bit, yet still leave bits unwritten, so this rewrites what differs pass after
// pass. The scheduler runs between transactions.
static iButtonBlankWriteResult rw1990_write_v1_low_power(
    OneWireHost* host,
    const uint8_t* data,
    size_t data_size,
    const iButtonWriteTargetContext* write_ctx) {
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];
    size_t left = SIZE_MAX; // until the blank is first read
    size_t fewest_left = SIZE_MAX;
    bool took_bits = false;
    uint8_t stalled = 0;
    uint8_t pass = 0;
    bool blank_reset = true;
    const char* stop;

    onewire_host_set_timings_short_write_0(host);

    // Reads the blank before each pass and after the last. An abort or a silent blank skips that
    // read and leaves `left` a pass old.
    for(;; ++pass) {
        if(!rw1990_low_power_read(host, rom, data_size, &blank_reset, write_ctx)) {
            stop = ibutton_blank_write_aborted(write_ctx) ? "aborted" : "no answer";
            break;
        }

        left = rw1990_bits_to_change(rom, data, data_size);

        // Done even if the last pass reset before its lock: these blanks take the lock, sent
        // without a reset, as ROM data
        if(left == 0) {
            stop = "done";
            break;
        }
        if(ibutton_blank_write_aborted(write_ctx)) {
            stop = "aborted";
            break;
        }
        if(pass >= RW1990_LOW_POWER_PASSES_MAX) {
            stop = "pass limit";
            break;
        }

        if(left < fewest_left) {
            took_bits = pass > 0; // the first read only sets the baseline
            fewest_left = left;
            stalled = 0;
        } else if(
            (pass == 1 && !blank_reset && left > RW1990_LOW_POWER_FEW_BITS) ||
            ++stalled >= RW1990_LOW_POWER_STALLED_MAX) {
            // A first pass that changed nothing without a reset: a key touched to the reader
            // mid-write faked the reset, so let the next blank type try
            stop = "stalled";
            break;
        }

        blank_reset = !rw1990_low_power_pass(host, data, rom, data_size, write_ctx);
    }

    onewire_host_set_timings_default(host);

    if(left == SIZE_MAX) {
        FURI_LOG_I(TAG, "Low-power write: %s before the first pass", stop);
    } else {
        FURI_LOG_I(
            TAG,
            "Low-power write: %s, %u passes, %u bits left at the last read",
            stop,
            pass,
            (unsigned)left);
    }

    if(left == 0) return iButtonBlankWriteDone;

    // It takes RW1990.1 bits, so another type's writer could only undo them
    return took_bits ? iButtonBlankWriteUnfinished : iButtonBlankWriteFailed;
}

iButtonBlankWriteResult rw1990_write_v1(
    OneWireHost* host,
    iButtonBlankKeyType type,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(type);

    FURI_CRITICAL_ENTER();

    const bool written = rw1990_write_v1_standard(host, data, IBUTTON_BLANK_ROM_SIZE);
    // TODO FL-3528: Better error handling
    const bool success = written && rw1990_read_and_compare(host, data, IBUTTON_BLANK_ROM_SIZE);

    FURI_CRITICAL_EXIT();

    if(written) return success ? iButtonBlankWriteDone : iButtonBlankWriteFailed;

    return rw1990_write_v1_low_power(host, data, IBUTTON_BLANK_ROM_SIZE, write_ctx);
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

static iButtonBlankWriteResult rw1990_2_write(
    OneWireHost* host,
    iButtonBlankKeyType type,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(type);
    UNUSED(write_ctx);

    FURI_CRITICAL_ENTER();
    const bool success = rw1990_write_v2(host, data, IBUTTON_BLANK_ROM_SIZE);
    FURI_CRITICAL_EXIT();

    return success ? iButtonBlankWriteDone : iButtonBlankWriteFailed;
}

const iButtonBlank ibutton_blank_rw1990_1 = {
    .name = "RW1990.1",
    .enabled_by_default = true,
    .write = {[iButtonBlankKeyTypeDallas] = rw1990_write_v1},
};

const iButtonBlank ibutton_blank_rw1990_2 = {
    .name = "RW1990.2",
    .enabled_by_default = true,
    .write = {[iButtonBlankKeyTypeDallas] = rw1990_2_write},
};
