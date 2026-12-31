#include "ibutton_extra_plugin.h"

#include <furi.h>
#include <furi_hal.h>
#include <one_wire/one_wire_host.h>
#include <flipper_application/flipper_application.h>
#include <stm32wbxx_ll_comp.h>

#define TAG "iButtonExtra"

/*
 * TM01x erase. A blank finalized as Cyfral or Metakom ignores 1-Wire and sends that code instead.
 * D2 74, least significant bit first, sent as whole bits on that code's bit period makes it go
 * quiet. About 30 ms later CA (Cyfral) or CB (Metakom) + a 0 bit clears the mode flag that the
 * same command + a 1 bit set when the blank was written, and the next reset gets a Dallas
 * presence. No reset comes between the word and the clear, as in a PIC16 TM01 eraser: a TMD-5S
 * resets the blank there, which on Flipper makes it start its code again.
 *
 * The comparator, with the RFID pull-down on, finds the code as when reading a Cyfral or Metakom
 * key, and follows it: some blanks' code never shows on the iButton pin. The word goes out on the
 * iButton pin, an open-drain output. Words take turns letting go of the pull-down at their first
 * low or keeping it on through the clear, so neither way is relied on alone: a 132 us Metakom
 * blank took the word both ways, and once missed it with the pull-down let go. Before the words,
 * the blank is powered off and on, as a blank written moments ago took none until lifted. The
 * reset after each clear reads the pin with the pull-down off, as its presence window was
 * measured, and a presence there only ends the words: as the pin does not see every blank's code,
 * only a key the comparator then finds silent, and that answers 1-Wire, counts as erased.
 */
#define TM01X_UNLOCK_WORD       0x74D2U
#define TM01X_UNLOCK_WORD_BITS  16U
#define TM01X_CMD_CLEAR_CYFRAL  0xCAU
#define TM01X_CMD_CLEAR_METAKOM 0xCBU

// Each edge buffer fills in about 13 ms of either code; the rest is for a blank pressed on late
#define TM01X_SENSE_MS         30
#define TM01X_EDGES_MAX        128U
// A missed edge doubles an interval, which the median outvotes
#define TM01X_PERIOD_MIN_US    60U
#define TM01X_PERIOD_MAX_US    250U
// Fewer periods than this within 1/16 of the median is noise, not a key sending its code
#define TM01X_PERIOD_MIN_COUNT 16U
// Resets that must all get a presence before a silent key counts as answering 1-Wire
#define TM01X_PRESENCE_RESETS  3U

// A Cyfral bit starts with a fall after a high this long; a low from this long after a presence
// ends is a code starting again
#define TM01X_HIGH_MIN_US         10U
// Falls followed before giving up: a start nibble shows within one 36-bit frame, and the word
// waits for the frame after it
#define TM01X_CYFRAL_FALLS_MAX    80U
#define TM01X_CYFRAL_FRAME_BITS   36U
// Long, long, long, short: the only three longs in a row of a Cyfral frame, as data nibbles
// carry one long each
#define TM01X_CYFRAL_START_NIBBLE 0x0EU

// Lows looked at for the Metakom sync: two frames
#define TM01X_METAKOM_LOWS_MAX   72U
// The word starts at the end of this bit of a Metakom frame, counted from the end of the sync
#define TM01X_METAKOM_WORD_AFTER 34U
// Bits whose low may not show before the word: the low after the sync can be shallow. As in the
// field-tested build
#define TM01X_METAKOM_UNREAD_MAX 2U

// One call keeps sending words for this long; the app calls again while its retry window lasts
#define TM01X_ATTEMPT_MS      1000U
// Words in a row that could not be sent before the blank counts as gone, as in the field-tested
// build
#define TM01X_WORD_MISSES_MAX 12U
// A blank that took the word goes quiet at once, but its own low can last this long past the word
#define TM01X_QUIET_FROM_US   50U
#define TM01X_QUIET_CHECK_MS  3U
// From the word to the clear, as a TMD-5S waits; the PIC16 eraser's 90 ms works too
#define TM01X_CLEAR_WAIT_MS   29U
// The PIC16 eraser waits 6.4 ms after the clear
#define TM01X_FLAG_WRITE_MS   7U
// The line held low before the words, which powers the blank off: 20 ms worked on every try in
// the field, so 100 for margin
#define TM01X_POWER_OFF_MS    100U

// After the RFID pull-down goes back on, before the code is followed: 2 ms often left it unseen
#define TM01X_PULL_ON_SETTLE_MS  10U
// After the pull-down lets go, before the reset reads the pin: what the field-tested build waited
#define TM01X_PULL_OFF_SETTLE_MS 2U

// The reset and write slots of a TMD-5S
#define TM01X_RESET_LOW_US          706U
// A cleared TM01A answers 33-46 us after the release, for 128-177 us
#define TM01X_PRESENCE_START_MAX_US 70U
#define TM01X_PRESENCE_MIN_US       60U
#define TM01X_PRESENCE_MAX_US       250U
// How long after the release the pin is watched: past the presence, it must stay high
#define TM01X_RESET_RECOVERY_US     575U
#define TM01X_SLOT_US               96U
#define TM01X_WRITE_0_LOW_US        81U
#define TM01X_WRITE_1_LOW_US        11U

static inline uint32_t tm01x_cycles(uint32_t us) {
    return us * furi_hal_cortex_instructions_per_microsecond();
}

static inline void tm01x_wait_until(uint32_t start, uint32_t us) {
    furi_hal_cortex_timer_wait((FuriHalCortexTimer){.start = start, .value = tm01x_cycles(us)});
}

/** The line as the comparator sees it: true while high. */
static inline bool tm01x_line_high(void) {
    return LL_COMP_ReadOutputLevel(COMP1) == LL_COMP_OUTPUT_LEVEL_HIGH;
}

// Edges the comparator reports: [0] falls, [1] rises
static struct {
    uint32_t count[2];
    uint32_t edges[2][TM01X_EDGES_MAX];
} tm01x_sense;

static void tm01x_sense_callback(bool level, void* context) {
    UNUSED(context);

    // level is true when the line just went low
    const size_t kind = level ? 0 : 1;
    if(tm01x_sense.count[kind] < TM01X_EDGES_MAX) {
        tm01x_sense.edges[kind][tm01x_sense.count[kind]++] = DWT->CYCCNT;
    }
}

static void tm01x_front_end_start(void) {
    furi_hal_rfid_pins_reset();
    furi_hal_rfid_pin_pull_pulldown();
    furi_hal_rfid_comp_start();
}

static void tm01x_front_end_stop(void) {
    furi_hal_rfid_comp_stop();
    furi_hal_rfid_pins_reset();
}

/** Median interval of edges that repeat one bit period, in CPU cycles, or 0. */
static uint32_t tm01x_steady_period(const uint32_t* edges, size_t edge_count) {
    const uint32_t cycles_per_us = furi_hal_cortex_instructions_per_microsecond();
    static uint32_t periods[TM01X_EDGES_MAX];
    size_t count = 0;

    for(size_t i = 1; i < edge_count; i++) {
        const uint32_t period = edges[i] - edges[i - 1];
        if(period < TM01X_PERIOD_MIN_US * cycles_per_us) continue;
        if(period > TM01X_PERIOD_MAX_US * cycles_per_us) continue;

        size_t j = count++;
        for(; j > 0 && periods[j - 1] > period; j--) {
            periods[j] = periods[j - 1];
        }
        periods[j] = period;
    }

    if(count < TM01X_PERIOD_MIN_COUNT) return 0;

    // A code repeats one bit period; noise on empty contacts spreads its intervals
    const uint32_t median = periods[count / 2];
    size_t steady = 0;
    for(size_t i = 0; i < count; i++) {
        const uint32_t diff = periods[i] > median ? periods[i] - median : median - periods[i];
        if(diff <= median / 16) steady++;
    }
    if(steady < TM01X_PERIOD_MIN_COUNT || steady * 4 < count * 3) return 0;
    return median;
}

/**
 * Bit period of the code the key on the contacts sends, in CPU cycles, or 0 if it sends none.
 * A Cyfral bit starts with a fall. A Metakom bit ends with a rise, while its falls move with the
 * data; a Cyfral nibble's rises move too, as it has one long low.
 */
static uint32_t tm01x_sense_period(bool* metakom) {
    tm01x_sense.count[0] = 0;
    tm01x_sense.count[1] = 0;
    furi_hal_rfid_comp_set_callback(tm01x_sense_callback, NULL);
    furi_delay_ms(TM01X_SENSE_MS);
    furi_hal_rfid_comp_set_callback(NULL, NULL);

    uint32_t period = tm01x_steady_period(tm01x_sense.edges[1], tm01x_sense.count[1]);
    *metakom = period != 0;
    if(!period) period = tm01x_steady_period(tm01x_sense.edges[0], tm01x_sense.count[0]);
    return period;
}

/**
 * The word's first 0: the pin holds the line low, so with release_pull the RFID pull-down lets go
 * of it here.
 */
static inline void tm01x_word_first_low(bool release_pull) {
    furi_hal_ibutton_pin_write(false);
    if(release_pull) furi_hal_rfid_pin_pull_release();
}

/**
 * Waits up to timeout cycles for a fall on the line after a high of TM01X_HIGH_MIN_US.
 * *rise is where that high began.
 */
static bool tm01x_line_wait_fall(uint32_t timeout, uint32_t* fall, uint32_t* rise) {
    const uint32_t high_min = tm01x_cycles(TM01X_HIGH_MIN_US);
    const uint32_t from = DWT->CYCCNT;
    uint32_t high_since = from;
    bool high = false;

    for(uint32_t now = from; now - from < timeout; now = DWT->CYCCNT) {
        if(tm01x_line_high()) {
            if(!high) high_since = now;
            high = true;
        } else if(high && now - high_since >= high_min) {
            *fall = now;
            *rise = high_since;
            return true;
        } else {
            high = false;
        }
    }

    return false;
}

/** Sends the word where the next Cyfral frame starts, in place of its start nibble. */
static bool tm01x_send_word_cyfral(uint32_t period_estimate, bool release_pull) {
    const uint32_t timeout = 3 * period_estimate;
    const uint32_t interval_min = period_estimate - period_estimate / 4;
    const uint32_t interval_max = period_estimate + period_estimate / 4;
    const uint32_t long_low = period_estimate * 7 / 16;

    uint32_t prev = 0;
    uint32_t fall = 0;
    uint32_t rise = 0;
    uint32_t sum = 0;
    uint32_t intervals = 0;
    uint32_t pattern = 0;
    // Falls left until the next frame starts, 0 while no start nibble has been seen
    uint32_t countdown = 0;
    bool sent = false;

    FURI_CRITICAL_ENTER();
    bool ok = tm01x_line_wait_fall(timeout, &prev, &rise);
    for(uint32_t falls = 1; ok && falls < TM01X_CYFRAL_FALLS_MAX; falls++) {
        if(!tm01x_line_wait_fall(timeout, &fall, &rise)) break;
        const uint32_t interval = fall - prev;
        const bool steady = interval >= interval_min && interval <= interval_max;

        // Checked first, so the word starts as close to the blank's fall as it can
        if(steady && countdown == 1) {
            // The word starts with a 0: hold the line low from the blank's own fall on, as the
            // TMD-5S does, with deadlines from that fall so no bit shifts the ones after it
            const uint32_t period = sum / intervals;
            tm01x_word_first_low(release_pull);
            for(uint32_t i = 0; i < TM01X_UNLOCK_WORD_BITS; i++) {
                furi_hal_ibutton_pin_write((TM01X_UNLOCK_WORD >> i) & 1U);
                furi_hal_cortex_timer_wait(
                    (FuriHalCortexTimer){.start = fall, .value = (i + 1) * period});
            }
            furi_hal_ibutton_pin_write(true);
            sent = true;
            break;
        }

        if(steady) {
            sum += interval;
            intervals++;
            // The low of the bit that started at prev ended at rise
            pattern = ((pattern << 1) | (rise - prev > long_low)) & 0x0FU;
            if(countdown) {
                countdown--;
            } else if(pattern == TM01X_CYFRAL_START_NIBBLE) {
                // prev was the nibble's last bit, frame bit 3: fall is bit 4, and the next frame
                // starts 32 falls on
                countdown = TM01X_CYFRAL_FRAME_BITS - 4;
            }
        } else {
            // A missed or extra fall breaks the bit count
            pattern = 0;
            countdown = 0;
        }
        prev = fall;
    }
    FURI_CRITICAL_EXIT();

    return sent;
}

/*
 * A Metakom bit is a high, then a low that ends the bit. The sync, frame bit 0, stays low
 * throughout, so a frame starts after the only low longer than a bit. The word goes out as whole
 * bits on the blank's bit period, as Cyfral's does, from the end of the frame's bit 34 on, where a
 * PIC16 eraser places it: bit 35 carries its first bit, a 0, the sync bit after it stays low and
 * carries none, and the next frame's bits 1-15 carry the rest.
 */
typedef enum {
    Tm01xMetakomBitRead,
    // Its low had not shown by 7/8 of a period, as with the shallow low after the sync
    Tm01xMetakomBitUnread,
    // Its low did not end in time: the blank is gone or something holds the line
    Tm01xMetakomBitLost,
} Tm01xMetakomBit;

/** Waits until the line reads level; false once timeout cycles have passed since from. */
static bool tm01x_line_wait_level(bool level, uint32_t from, uint32_t timeout) {
    while(tm01x_line_high() != level) {
        if(DWT->CYCCNT - from > timeout) return false;
    }
    return true;
}

/**
 * Waits for the rise that ends the blank's next bit and moves end to it. A bit is a high, then a
 * low from 0.4-0.75 of the bit on, so a bit whose low has not shown by 7/8 of a period is taken
 * to end one period on.
 */
static Tm01xMetakomBit tm01x_metakom_next_bit(uint32_t* end, uint32_t period) {
    const uint32_t from = *end;
    const uint32_t look_from = period / 4;
    const uint32_t low_by = period * 7 / 8;
    const uint32_t rise_from = period * 3 / 4;
    const uint32_t rise_by = period + period / 4;

    furi_hal_cortex_timer_wait((FuriHalCortexTimer){.start = from, .value = look_from});
    bool low = false;
    for(;;) {
        const uint32_t elapsed = DWT->CYCCNT - from;
        if(!tm01x_line_high()) {
            low = true;
            if(elapsed > rise_by) return Tm01xMetakomBitLost;
        } else if(low && elapsed >= rise_from) {
            *end = DWT->CYCCNT;
            return Tm01xMetakomBitRead;
        } else {
            // A blip of a shallow low does not end the bit
            low = false;
            if(elapsed > low_by) break;
        }
    }

    furi_hal_cortex_timer_wait((FuriHalCortexTimer){.start = from, .value = period});
    *end = from + period;
    return Tm01xMetakomBitUnread;
}

/** Sends the word from the end of bit 34 of a Metakom frame on. */
static bool tm01x_send_word_metakom(uint32_t period, bool release_pull) {
    const uint32_t timeout = 3 * period;

    FURI_CRITICAL_ENTER();
    bool ok = tm01x_line_wait_level(true, DWT->CYCCNT, timeout);
    uint32_t mark = DWT->CYCCNT;
    bool synced = false;
    for(uint32_t lows = 0; ok && !synced && lows < TM01X_METAKOM_LOWS_MAX; lows++) {
        ok = tm01x_line_wait_level(false, mark, timeout);
        const uint32_t fall = DWT->CYCCNT;
        ok = ok && tm01x_line_wait_level(true, fall, timeout);
        mark = DWT->CYCCNT;
        synced = mark - fall > period;
    }
    ok = ok && synced;

    // The bits up to the word also time the blank's bit period on the line
    const uint32_t sync_end = mark;
    uint32_t unread = 0;
    for(uint32_t bit = 0; ok && bit < TM01X_METAKOM_WORD_AFTER; bit++) {
        const Tm01xMetakomBit next = tm01x_metakom_next_bit(&mark, period);
        if(next == Tm01xMetakomBitUnread) unread++;
        ok = next != Tm01xMetakomBitLost && unread <= TM01X_METAKOM_UNREAD_MAX;
    }

    if(ok) {
        const uint32_t bit_period = (mark - sync_end) / TM01X_METAKOM_WORD_AFTER;
        tm01x_word_first_low(release_pull);
        for(uint32_t i = 0; i <= TM01X_UNLOCK_WORD_BITS; i++) {
            // Slot 1 is the next sync, held low like the word's first bit before it
            const uint32_t word_bit = i < 2 ? 0 : i - 1;
            furi_hal_ibutton_pin_write((TM01X_UNLOCK_WORD >> word_bit) & 1U);
            furi_hal_cortex_timer_wait(
                (FuriHalCortexTimer){.start = mark, .value = (i + 1) * bit_period});
        }
        furi_hal_ibutton_pin_write(true);
    }
    FURI_CRITICAL_EXIT();

    return ok;
}

/**
 * True if the line holds one level: a blank that took the word stops sending its code. The
 * comparator idles high with the RFID pull-down on; with it let go, low, with the code's highs
 * still on it. Takes the whole window either way, so the clear after it goes out on time.
 */
static bool tm01x_line_stays_quiet(void) {
    furi_delay_us(TM01X_QUIET_FROM_US);
    const uint32_t from = DWT->CYCCNT;
    const uint32_t window = tm01x_cycles(TM01X_QUIET_CHECK_MS * 1000U);
    const bool level = tm01x_line_high();
    const bool quiet = !tm01x_line_wait_level(!level, from, window);
    furi_hal_cortex_timer_wait((FuriHalCortexTimer){.start = from, .value = window});
    return quiet;
}

static void tm01x_write_bit(bool bit) {
    const uint32_t start = DWT->CYCCNT;
    furi_hal_ibutton_pin_write(false);
    tm01x_wait_until(start, bit ? TM01X_WRITE_1_LOW_US : TM01X_WRITE_0_LOW_US);
    furi_hal_ibutton_pin_write(true);
    tm01x_wait_until(start, TM01X_SLOT_US);
}

/** Writes CA or CB + a 0 bit, with no reset before it, then gives the blank time to store it. */
static void tm01x_clear_flag(bool metakom) {
    const uint8_t command = metakom ? TM01X_CMD_CLEAR_METAKOM : TM01X_CMD_CLEAR_CYFRAL;

    FURI_CRITICAL_ENTER();
    for(size_t i = 0; i < 8; i++) {
        tm01x_write_bit((command >> i) & 1U);
    }
    tm01x_write_bit(false);
    FURI_CRITICAL_EXIT();
    furi_delay_ms(TM01X_FLAG_WRITE_MS);
}

/** Resets the blank; true if it answers with a Dallas presence, as a cleared blank does. */
static bool tm01x_reset_gets_dallas(void) {
    const uint32_t cycles_per_us = furi_hal_cortex_instructions_per_microsecond();
    uint32_t start = 0;
    uint32_t end = 0;
    bool low_again = false;
    const uint32_t watch = tm01x_cycles(TM01X_RESET_RECOVERY_US);
    const uint32_t high_min = tm01x_cycles(TM01X_HIGH_MIN_US);

    FURI_CRITICAL_ENTER();
    const uint32_t low = DWT->CYCCNT;
    furi_hal_ibutton_pin_write(false);
    tm01x_wait_until(low, TM01X_RESET_LOW_US);
    furi_hal_ibutton_pin_write(true);
    const uint32_t release = DWT->CYCCNT;

    // The presence is the first low after the pin rose. A blank that restarts its code also
    // opens with a low that size, but lows again within a bit, where a presence is followed by
    // silence.
    bool risen = false;
    while(DWT->CYCCNT - release < watch) {
        const bool high = furi_hal_gpio_read(&gpio_ibutton);
        const uint32_t now = DWT->CYCCNT;
        if(high) {
            if(start && !end) end = now;
            risen = true;
        } else if(risen && !start) {
            start = now;
        } else if(end && now - end >= high_min) {
            low_again = true;
        }
    }
    FURI_CRITICAL_EXIT();

    if(!end || low_again) return false;
    const uint32_t start_us = (start - release) / cycles_per_us;
    const uint32_t length_us = (end - start) / cycles_per_us;
    return start_us <= TM01X_PRESENCE_START_MAX_US && length_us >= TM01X_PRESENCE_MIN_US &&
           length_us <= TM01X_PRESENCE_MAX_US;
}

static bool tm01x_answers_1wire(OneWireHost* host) {
    bool present = true;
    for(size_t i = 0; i < TM01X_PRESENCE_RESETS && present; i++) {
        FURI_CRITICAL_ENTER();
        present = onewire_host_reset(host);
        FURI_CRITICAL_EXIT();
    }
    return present;
}

/**
 * For a key that sent no code: true if it answers 1-Wire and still sends none. A blank pressed on
 * late leaves its code's period in *period.
 */
static bool tm01x_silent_key_answers(OneWireHost* host, uint32_t* period, bool* metakom) {
    tm01x_front_end_stop();
    onewire_host_start(host);
    if(!tm01x_answers_1wire(host)) return false;

    // A locked blank's code can pass for presence pulses: sense again, as one pressed on late
    // sends its code by now
    tm01x_front_end_start();
    *period = tm01x_sense_period(metakom);
    return !*period;
}

static iButtonTm01xEraseResult
    tm01x_unlock_and_clear(OneWireHost* host, uint32_t period, bool metakom) {
    uint32_t words = 0;
    // Words the blank went quiet after: [1] with the pull-down let go, [0] kept
    uint32_t quiet[2] = {0};
    uint32_t misses = 0;
    bool pulled = true;
    bool presence = false;

    // Cycles, not ticks: the critical sections hold the tick interrupt off
    const FuriHalCortexTimer budget = furi_hal_cortex_timer_get(TM01X_ATTEMPT_MS * 1000U);
    while(!presence && misses < TM01X_WORD_MISSES_MAX &&
          !furi_hal_cortex_timer_is_expired(budget)) {
        if(!pulled) {
            furi_hal_rfid_pin_pull_pulldown();
            furi_delay_ms(TM01X_PULL_ON_SETTLE_MS);
            pulled = true;
        }

        const bool release_pull = words % 2 == 0;
        const bool sent = metakom ? tm01x_send_word_metakom(period, release_pull) :
                                    tm01x_send_word_cyfral(period, release_pull);
        if(!sent) {
            misses++;
            continue;
        }
        misses = 0;
        words++;
        // Counted only. Skipping the clear and the reset after a word the line did not go quiet
        // after lost the code for good in the field: one word, then no frame found again.
        if(tm01x_line_stays_quiet()) quiet[release_pull]++;

        furi_delay_ms(TM01X_CLEAR_WAIT_MS - TM01X_QUIET_CHECK_MS);
        tm01x_clear_flag(metakom);
        // A word sent with the pull-down kept still has it on
        if(!release_pull) {
            furi_hal_rfid_pin_pull_release();
            furi_delay_ms(TM01X_PULL_OFF_SETTLE_MS);
        }
        pulled = false;
        presence = tm01x_reset_gets_dallas();
    }

    // Decided as at the start of a call, see the top. This also covers a check that missed a
    // cleared blank's presence: the blank is silent, so no word after it can be sent.
    bool cleared = false;
    const char* outcome = "not cleared";
    if(words) {
        uint32_t late_period = 0;
        bool late_metakom = false;
        // No settle: a code that runs on fills the edge buffers well within the 30 ms sensed
        tm01x_front_end_start();
        if(tm01x_sense_period(&late_metakom)) {
            outcome = "not cleared: code again";
        } else if(!tm01x_silent_key_answers(host, &late_period, &late_metakom)) {
            outcome = late_period ? "not cleared: 1-Wire, then code" :
                                    "not cleared: silent, no 1-Wire";
        } else {
            cleared = true;
            outcome = "cleared";
        }
    }

    // Logged only now: a log line takes milliseconds
    FURI_LOG_I(
        TAG,
        "%s, %lu us a bit: %lu words, %lu + %lu quiet after (pull-down let go + kept), %s, %s%s",
        metakom ? "Metakom" : "Cyfral",
        period / furi_hal_cortex_instructions_per_microsecond(),
        words,
        quiet[1],
        quiet[0],
        presence ? "a presence" : "no presence",
        outcome,
        misses >= TM01X_WORD_MISSES_MAX ? ", stopped: the last words could not be sent" : "");

    // The app retries both for a while, then gives up
    if(cleared) return iButtonTm01xEraseResultErased;
    return words ? iButtonTm01xEraseResultStillLocked : iButtonTm01xEraseResultFailed;
}

/** Powers the blank off and on, as lifting it does: an iButton is powered through its line. */
static void tm01x_power_cycle(OneWireHost* host) {
    onewire_host_start(host);
    furi_hal_ibutton_pin_write(false);
    furi_delay_ms(TM01X_POWER_OFF_MS);
    furi_hal_ibutton_pin_write(true);
    tm01x_front_end_start();
}

/**
 * What is on the contacts; call with the front end running. A code leaves its period in *period,
 * and the result is then NoKey.
 */
static iButtonTm01xEraseResult
    tm01x_sense_key(OneWireHost* host, uint32_t* period, bool* metakom) {
    *period = tm01x_sense_period(metakom);
    // A silent key is either missing or waiting for 1-Wire commands
    if(!*period && tm01x_silent_key_answers(host, period, metakom)) {
        FURI_LOG_I(TAG, "Silent and answers 1-Wire: not locked");
        return iButtonTm01xEraseResultNotLocked;
    }
    return iButtonTm01xEraseResultNoKey;
}

static iButtonTm01xEraseResult tm01x_erase(void) {
    // The CPU cycle counter times the words and the attempt, and it stops while the CPU sleeps,
    // which it may do in the waits on battery
    furi_hal_power_insomnia_enter();
    OneWireHost* host = onewire_host_alloc(&gpio_ibutton);
    onewire_host_set_timings_tm01x(host);

    tm01x_front_end_start();
    bool metakom = false;
    uint32_t period = 0;
    iButtonTm01xEraseResult result = tm01x_sense_key(host, &period, &metakom);

    if(period) {
        tm01x_power_cycle(host);
        result = tm01x_sense_key(host, &period, &metakom);
        if(period) {
            // The comparator follows the code, and the pin sends the words
            onewire_host_start(host);
            result = tm01x_unlock_and_clear(host, period, metakom);
        } else if(result == iButtonTm01xEraseResultNoKey) {
            // Failed, not NoKey: a blank still on the pins must end in a message. A lifted one
            // shows as missing on the next call.
            FURI_LOG_I(TAG, "No code and no 1-Wire after powering the blank off and on");
            result = iButtonTm01xEraseResultFailed;
        }
    }

    tm01x_front_end_stop();
    onewire_host_free(host);
    furi_hal_power_insomnia_exit();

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
