#include "ibutton_extra_plugin.h"

#include <furi.h>
#include <furi_hal.h>
#include <one_wire/one_wire_host.h>
#include <flipper_application/flipper_application.h>

#define TAG "iButtonExtra"

/*
 * TM01x erase, as a TMD-5S duplicator does it.
 *
 * A finalized blank does not answer 1-Wire: powered, it keeps sending its Cyfral or Metakom
 * code. It answers 1-Wire again, until it is powered off, after it receives the word D2 74
 * (least significant bit first) as plain line levels, one bit per bit period of its own code -
 * about 100 us for Cyfral and 130 us for Metakom. Then B6 and B4 read the Cyfral and Metakom
 * flags, and CA or CB followed by a 0 bit clears them. A cleared blank is a Dallas blank again,
 * still holding the bits of its last code.
 */
#define TM01X_UNLOCK_WORD      0x74D2U
#define TM01X_UNLOCK_WORD_BITS 16U
#define TM01X_CMD_READ_CYFRAL  0xB6
#define TM01X_CMD_READ_METAKOM 0xB4
#define TM01X_CMD_SET_CYFRAL   0xCA
#define TM01X_CMD_SET_METAKOM  0xCB

// Long enough for dozens of bits of either code
#define TM01X_SENSE_MS         30
#define TM01X_EDGES_MAX        128U
#define TM01X_PERIOD_MIN_US    60U
#define TM01X_PERIOD_MAX_US    250U
// Fewer periods than this is noise, not a key sending its code
#define TM01X_PERIOD_MIN_COUNT 16U

// The TMD-5S resets the blank 23-30 ms after the unlock word, and sends the word again if the
// blank does not answer
#define TM01X_UNLOCK_SETTLE_MS 25
#define TM01X_UNLOCK_TRIES     3
// The TMD-5S waits 5 ms after writing a flag
#define TM01X_FLAG_WRITE_MS    5

#define TM01X_RESET_LOW_US 740U
#define TM01X_RESET_END_US 585U

static struct {
    uint32_t last_edge;
    uint32_t count;
    uint32_t durations[TM01X_EDGES_MAX];
} tm01x_sense;

static void tm01x_sense_callback(bool level, void* context) {
    UNUSED(level);
    UNUSED(context);

    const uint32_t now = DWT->CYCCNT;
    if(tm01x_sense.count < TM01X_EDGES_MAX) {
        tm01x_sense.durations[tm01x_sense.count++] = now - tm01x_sense.last_edge;
    }
    tm01x_sense.last_edge = now;
}

/** Bit period of the code the key on the contacts sends, in CPU cycles, or 0 if it sends none. */
static uint32_t tm01x_sense_period(void) {
    tm01x_sense.count = 0;
    tm01x_sense.last_edge = DWT->CYCCNT;

    // Same front end as reading a Cyfral or Metakom key
    furi_hal_rfid_pins_reset();
    furi_hal_rfid_pin_pull_pulldown();
    furi_hal_rfid_comp_set_callback(tm01x_sense_callback, NULL);
    furi_hal_rfid_comp_start();
    furi_delay_ms(TM01X_SENSE_MS);
    furi_hal_rfid_comp_stop();
    furi_hal_rfid_comp_set_callback(NULL, NULL);
    furi_hal_rfid_pins_reset();

    // Each bit is one low and one high, so two neighbouring intervals inside a bit span a period.
    // Pairs that straddle two bits match it at least half the time, so the median is the period.
    const uint32_t cycles_per_us = furi_hal_cortex_instructions_per_microsecond();
    static uint32_t periods[TM01X_EDGES_MAX];
    size_t count = 0;

    // The first interval runs from the start of sensing, not from an edge
    for(size_t i = 2; i < tm01x_sense.count; i++) {
        const uint32_t period = tm01x_sense.durations[i - 1] + tm01x_sense.durations[i];
        if(period < TM01X_PERIOD_MIN_US * cycles_per_us) continue;
        if(period > TM01X_PERIOD_MAX_US * cycles_per_us) continue;

        size_t j = count++;
        for(; j > 0 && periods[j - 1] > period; j--) {
            periods[j] = periods[j - 1];
        }
        periods[j] = period;
    }

    if(count < TM01X_PERIOD_MIN_COUNT) return 0;

    return periods[count / 2];
}

static void tm01x_send_unlock_word(uint32_t period) {
    FURI_CRITICAL_ENTER();
    // Deadlines from one start, so a late edge does not shift the bits after it
    const uint32_t start = DWT->CYCCNT;
    for(uint32_t i = 0; i < TM01X_UNLOCK_WORD_BITS; i++) {
        furi_hal_ibutton_pin_write((TM01X_UNLOCK_WORD >> i) & 1U);
        while(DWT->CYCCNT - start < (i + 1) * period) {
        }
    }
    furi_hal_ibutton_pin_write(true);
    FURI_CRITICAL_EXIT();
}

/*
 * Reset that only counts an unlocked blank's presence: it starts 4 us after the release and
 * lasts 166-219 us. A single sample, as onewire_host_reset() takes, can land in a low of the
 * Cyfral or Metakom code (88 us at most) and see a presence that is not there.
 */
static bool tm01x_service_reset(void) {
    furi_hal_ibutton_pin_write(false);
    furi_delay_us(TM01X_RESET_LOW_US);
    furi_hal_ibutton_pin_write(true);

    // Samples at 25, 85 and 145 us: all inside a presence, never all inside one code low
    bool present = true;
    for(size_t i = 0; i < 3; i++) {
        furi_delay_us(i == 0 ? 25 : 60);
        present &= !furi_hal_gpio_read(&gpio_ibutton);
    }

    furi_delay_us(TM01X_RESET_END_US);
    return present;
}

static bool tm01x_read_flag(OneWireHost* host, uint8_t command, bool* flag) {
    FURI_CRITICAL_ENTER();
    const bool present = tm01x_service_reset();
    if(present) {
        onewire_host_write(host, command);
        *flag = onewire_host_read_bit(host);
    }
    FURI_CRITICAL_EXIT();

    return present;
}

static bool tm01x_clear_flag(OneWireHost* host, uint8_t command) {
    FURI_CRITICAL_ENTER();
    const bool present = tm01x_service_reset();
    if(present) {
        onewire_host_write(host, command);
        onewire_host_write_bit(host, false);
    }
    FURI_CRITICAL_EXIT();

    if(present) furi_delay_ms(TM01X_FLAG_WRITE_MS);
    return present;
}

static iButtonTm01xEraseResult tm01x_unlock_and_clear(OneWireHost* host, uint32_t period) {
    bool cyfral = false;
    bool metakom = false;

    bool unlocked = false;
    for(size_t i = 0; i < TM01X_UNLOCK_TRIES && !unlocked; i++) {
        tm01x_send_unlock_word(period);
        furi_delay_ms(TM01X_UNLOCK_SETTLE_MS);
        unlocked = tm01x_read_flag(host, TM01X_CMD_READ_CYFRAL, &cyfral);
    }

    if(!unlocked || !tm01x_read_flag(host, TM01X_CMD_READ_METAKOM, &metakom)) {
        FURI_LOG_W(TAG, "No answer to the unlock word at %lu cycles a bit", period);
        return iButtonTm01xEraseResultFailed;
    }

    FURI_LOG_I(TAG, "Unlocked, Cyfral %d, Metakom %d", cyfral, metakom);

    if(cyfral && !tm01x_clear_flag(host, TM01X_CMD_SET_CYFRAL)) {
        return iButtonTm01xEraseResultFailed;
    }
    if(metakom && !tm01x_clear_flag(host, TM01X_CMD_SET_METAKOM)) {
        return iButtonTm01xEraseResultFailed;
    }

    if(!tm01x_read_flag(host, TM01X_CMD_READ_CYFRAL, &cyfral) ||
       !tm01x_read_flag(host, TM01X_CMD_READ_METAKOM, &metakom) || cyfral || metakom) {
        FURI_LOG_W(TAG, "Flags not cleared, Cyfral %d, Metakom %d", cyfral, metakom);
        return iButtonTm01xEraseResultFailed;
    }

    return iButtonTm01xEraseResultErased;
}

static iButtonTm01xEraseResult tm01x_erase(void) {
    const uint32_t period = tm01x_sense_period();

    OneWireHost* host = onewire_host_alloc(&gpio_ibutton);
    onewire_host_start(host);
    onewire_host_set_timings_tm01x(host);

    iButtonTm01xEraseResult result;
    if(period) {
        result = tm01x_unlock_and_clear(host, period);
    } else {
        // A silent key is either missing or waiting for 1-Wire commands
        FURI_CRITICAL_ENTER();
        const bool present = onewire_host_reset(host);
        FURI_CRITICAL_EXIT();
        result = present ? iButtonTm01xEraseResultNotLocked : iButtonTm01xEraseResultNoKey;
    }

    onewire_host_stop(host);
    onewire_host_free(host);

    return result;
}

static const iButtonExtraPlugin ibutton_extra_plugin = {
    .tm01x_erase = tm01x_erase,
};

static const FlipperAppPluginDescriptor ibutton_extra_plugin_descriptor = {
    .appid = IBUTTON_EXTRA_PLUGIN_APP_ID,
    .ep_api_version = IBUTTON_EXTRA_PLUGIN_API_VERSION,
    .entry_point = &ibutton_extra_plugin,
};

const FlipperAppPluginDescriptor* ibutton_extra_plugin_ep(void) {
    return &ibutton_extra_plugin_descriptor;
}
