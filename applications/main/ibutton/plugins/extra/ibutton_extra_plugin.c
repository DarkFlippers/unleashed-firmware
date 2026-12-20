#include "ibutton_extra_plugin.h"

#include <furi.h>
#include <furi_hal.h>
#include <one_wire/one_wire_host.h>
#include <flipper_application/flipper_application.h>

#define TAG "iButtonExtra"

/*
 * TM01x erase, after a TMD-5S. A finalized blank ignores 1-Wire and sends its code (bit ~104 us
 * Cyfral, ~132 us Metakom). D2 74, LSB first, as line levels at that bit period makes it answer
 * 1-Wire; then B6/B4 + a read slot read the Cyfral/Metakom flag, CA/CB + a 0 bit clears it.
 */
#define TM01X_UNLOCK_WORD      0x74D2U
#define TM01X_UNLOCK_WORD_BITS 16U
#define TM01X_CMD_READ_CYFRAL  0xB6
#define TM01X_CMD_READ_METAKOM 0xB4
#define TM01X_CMD_FLAG_CYFRAL  0xCA
#define TM01X_CMD_FLAG_METAKOM 0xCB

// The edge buffer fills in under 10 ms of either code; the rest is for a blank pressed on late
#define TM01X_SENSE_MS         30
#define TM01X_EDGES_MAX        128U
// Keeps every pair sum of both codes (69-176 us), so the median is not skewed
#define TM01X_PERIOD_MIN_US    60U
#define TM01X_PERIOD_MAX_US    250U
// Fewer periods than this is noise, not a key sending its code
#define TM01X_PERIOD_MIN_COUNT 16U

// The TMD-5S resets the blank 23-30 ms after the unlock word
#define TM01X_UNLOCK_SETTLE_MS 25
// The word can collide with the blank's own code: the TMD-5S resent a collided Metakom word
#define TM01X_UNLOCK_TRIES     3
// The TMD-5S waits 5 ms after writing a flag
#define TM01X_FLAG_WRITE_MS    5

// Reset low as in onewire_host_set_timings_tm01x() (TMD-5S: 706 us)
#define TM01X_RESET_LOW_US      740U
// Presence samples at 25, 45, ... 145 us after the release
#define TM01X_PRESENCE_FIRST_US 25U
#define TM01X_PRESENCE_STEP_US  20U
#define TM01X_PRESENCE_SAMPLES  7U
// Same recovery as onewire_host_reset() leaves before the next slot
#define TM01X_RESET_RECOVERY_US 410U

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

    // Pairs inside a bit sum to the period; pairs across bits miss it as often above as below,
    // so the median is the period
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
        furi_hal_cortex_timer_wait(
            (FuriHalCortexTimer){.start = start, .value = (i + 1) * period});
    }
    furi_hal_ibutton_pin_write(true);
    FURI_CRITICAL_EXIT();
}

/*
 * Reset that wants the whole presence (4 us after the release, 166-219 us long), not the one
 * sample onewire_host_reset() takes: the code of a blank that did not unlock has lows of up to
 * 88 us and highs of at least 34 us, so it cannot hold all samples low.
 */
static bool tm01x_service_reset(void) {
    furi_hal_ibutton_pin_write(false);
    furi_delay_us(TM01X_RESET_LOW_US);
    furi_hal_ibutton_pin_write(true);

    bool present = true;
    furi_delay_us(TM01X_PRESENCE_FIRST_US);
    for(size_t i = 0; i < TM01X_PRESENCE_SAMPLES; i++) {
        if(i) furi_delay_us(TM01X_PRESENCE_STEP_US);
        present &= !furi_hal_gpio_read(&gpio_ibutton);
    }

    furi_delay_us(TM01X_RESET_RECOVERY_US);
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
    const uint32_t period_us = period / furi_hal_cortex_instructions_per_microsecond();
    bool cyfral = false;
    bool metakom = false;

    bool unlocked = false;
    for(size_t i = 0; i < TM01X_UNLOCK_TRIES && !unlocked; i++) {
        tm01x_send_unlock_word(period);
        furi_delay_ms(TM01X_UNLOCK_SETTLE_MS);
        unlocked = tm01x_read_flag(host, TM01X_CMD_READ_CYFRAL, &cyfral);
    }

    if(!unlocked) {
        FURI_LOG_W(TAG, "No answer to the unlock word at %lu us a bit", period_us);
        return iButtonTm01xEraseResultFailed;
    }

    if(!tm01x_read_flag(host, TM01X_CMD_READ_METAKOM, &metakom)) {
        FURI_LOG_W(TAG, "Lost the blank after the unlock");
        return iButtonTm01xEraseResultFailed;
    }

    FURI_LOG_I(TAG, "Unlocked at %lu us a bit: Cyfral %d, Metakom %d", period_us, cyfral, metakom);

    // It sent a code, so a flag must be set: none means the reads are not to be trusted
    if(!cyfral && !metakom) {
        FURI_LOG_W(TAG, "No mode flag set");
        return iButtonTm01xEraseResultFailed;
    }

    if((cyfral && !tm01x_clear_flag(host, TM01X_CMD_FLAG_CYFRAL)) ||
       (metakom && !tm01x_clear_flag(host, TM01X_CMD_FLAG_METAKOM)) ||
       !tm01x_read_flag(host, TM01X_CMD_READ_CYFRAL, &cyfral) ||
       !tm01x_read_flag(host, TM01X_CMD_READ_METAKOM, &metakom)) {
        FURI_LOG_W(TAG, "Lost the blank while clearing");
        return iButtonTm01xEraseResultFailed;
    }

    if(cyfral || metakom) {
        FURI_LOG_W(TAG, "Flags still set: Cyfral %d, Metakom %d", cyfral, metakom);
        return iButtonTm01xEraseResultFailed;
    }

    return iButtonTm01xEraseResultErased;
}

static iButtonTm01xEraseResult tm01x_erase(void) {
    uint32_t period = tm01x_sense_period();

    OneWireHost* host = onewire_host_alloc(&gpio_ibutton);
    onewire_host_set_timings_tm01x(host);
    onewire_host_start(host);

    iButtonTm01xEraseResult result = iButtonTm01xEraseResultNoKey;
    if(!period) {
        // A silent key is either missing or waiting for 1-Wire commands
        FURI_CRITICAL_ENTER();
        const bool present = onewire_host_reset(host);
        FURI_CRITICAL_EXIT();

        if(present) {
            // A locked blank pressed on late in the first window sends its code by now
            period = tm01x_sense_period();
            onewire_host_start(host);
            if(!period) result = iButtonTm01xEraseResultNotLocked;
        }
    }

    if(period) result = tm01x_unlock_and_clear(host, period);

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
