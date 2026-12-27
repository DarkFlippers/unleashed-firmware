#ifndef FW_CFG_unit_tests

#include "nfc.h"

#include <furi_hal_nfc.h>
#include <furi/furi.h>
#include <stm32wbxx.h>

#define TAG "Nfc"

#define NFC_MAX_BUFFER_SIZE (256)

// How far ISO14443A tag frames land from the reader frames around them, in 64 MHz cycles,
// measured against a Proxmark3 reader's own trace: 324 fc early after a FIFO TX (TXE IRQ),
// 390 fc late after a transparent TX, which returns only once the bus is back to SPI
#define NFC_TRACE_FIFO_TX_LAG         (1529U)
#define NFC_TRACE_TRANSPARENT_TX_LEAD (1841U)

// UID as the chip sends it (4 or 7 bytes), ATQA and SAK
#define NFC_TRACE_COL_RES_MAX (10U)

// From RXS to the end of an unanswered frame, in 64 MHz cycles: 7 bits took 50-60 us, 8 bits
// with parity 78 us (PM3 reader). Shorter than the minimum means the stamps raced
#define NFC_TRACE_SHORT_FRAME_MIN_CYCLES (40U * 64U)
#define NFC_TRACE_SHORT_FRAME_MAX_CYCLES (66U * 64U)

// Known 7-bit frames, for when the timing is lost (REQA's RXS and end can share one IRQ edge):
// REQA, WUPA and the magic-card wake-ups
#define NFC_TRACE_REQA        (0x26U)
#define NFC_TRACE_WUPA        (0x52U)
#define NFC_TRACE_MAGIC_WUPC1 (0x40U)
#define NFC_TRACE_GDM_WUPC1   (0x20U)

#define BITS_IN_BYTE (8U)

#define NFC_FELICA_LISTENER_RESPONSE_TIME_A_FC (512 * 64)
#define NFC_FELICA_LISTENER_RESPONSE_TIME_B_FC (256 * 64)

typedef enum {
    NfcStateIdle,
    NfcStateRunning,
} NfcState;

typedef enum {
    NfcPollerStateStart,
    NfcPollerStateReady,
    NfcPollerStateReset,
    NfcPollerStateStop,

    NfcPollerStateNum,
} NfcPollerState;

typedef enum {
    NfcCommStateIdle,
    NfcCommStateWaitBlockTxTimer,
    NfcCommStateReadyTx,
    NfcCommStateWaitTxEnd,
    NfcCommStateWaitRxStart,
    NfcCommStateWaitRxEnd,
    NfcCommStateFailed,
} NfcCommState;

typedef enum {
    NfcConfigurationStateIdle,
    NfcConfigurationStateDone,
} NfcConfigurationState;

struct Nfc {
    NfcState state;
    NfcPollerState poller_state;
    NfcCommState comm_state;
    NfcConfigurationState config_state;
    NfcMode mode;
    NfcTech tech;

    uint32_t fdt_listen_fc;
    uint32_t mask_rx_time_fc;
    uint32_t fdt_poll_fc;
    uint32_t fdt_poll_poll_us;
    uint32_t guard_time_us;
    NfcEventCallback callback;
    void* context;

    uint8_t tx_buffer[NFC_MAX_BUFFER_SIZE];
    size_t tx_bits;
    uint8_t rx_buffer[NFC_MAX_BUFFER_SIZE];
    size_t rx_bits;

    NfcTraceCallback trace_callback;
    void* trace_context;
    uint32_t trace_flags;
    BitBuffer* trace_frame;
    uint32_t trace_rx_start;
    uint32_t trace_rx_end;
    bool trace_rx_started;
    bool trace_rx_parity;
    bool trace_rx_pending;
    uint8_t trace_col_res[NFC_TRACE_COL_RES_MAX];
    size_t trace_col_res_len;

    FuriThread* worker_thread;
};

// ISO15693 and Texkom frames are decoded in software, so no chip IRQ marks their end
static bool nfc_trace_irq_timed(const Nfc* instance) {
    return instance->tech == NfcTechIso14443a || instance->tech == NfcTechFelica;
}

static uint32_t nfc_trace_time(const Nfc* instance) {
    return nfc_trace_irq_timed(instance) ? furi_hal_nfc_get_irq_timestamp() : DWT->CYCCNT;
}

static void nfc_trace(
    Nfc* instance,
    NfcTraceEventType type,
    const BitBuffer* frame,
    bool parity,
    uint32_t start,
    uint32_t end) {
    const NfcTraceEvent event = {
        .type = type,
        .frame = frame,
        .parity = parity,
        .start = start,
        .end = end,
    };
    instance->trace_callback(&event, instance->trace_context);
}

// End of a transmission: the TXE IRQ if it came during the call (the ISO14443-3A HAL waits
// for it), else now
static uint32_t nfc_trace_tx_end(const Nfc* instance, uint32_t start) {
    const uint32_t now = DWT->CYCCNT;
    if(nfc_trace_irq_timed(instance)) {
        const uint32_t irq = furi_hal_nfc_get_irq_timestamp();
        if(irq - start <= now - start) {
            return irq + (instance->tech == NfcTechIso14443a ? NFC_TRACE_FIFO_TX_LAG : 0);
        }
    }
    return now;
}

static void nfc_rx_decode(const Nfc* instance, BitBuffer* buffer, bool parity) {
    if(parity) {
        bit_buffer_copy_bytes_with_parity(buffer, instance->rx_buffer, instance->rx_bits);
    } else {
        bit_buffer_copy_bits(buffer, instance->rx_buffer, instance->rx_bits);
    }
}

// A reader frame is reported after the reply to it, so tracing does not delay that reply
static void nfc_trace_flush_rx(Nfc* instance) {
    if(!instance->trace_rx_pending) return;
    instance->trace_rx_pending = false;

    // Decoded again from rx_buffer: the 3A listener trims the CRC off the event's buffer in place
    nfc_rx_decode(instance, instance->trace_frame, instance->trace_rx_parity);
    nfc_trace(
        instance,
        NfcTraceEventTypeRx,
        instance->trace_frame,
        instance->trace_rx_parity,
        instance->trace_rx_start,
        instance->trace_rx_end);
}

static void
    nfc_trace_tx(Nfc* instance, const BitBuffer* frame, bool parity, uint32_t start, uint32_t end) {
    nfc_trace_flush_rx(instance);
    nfc_trace(instance, NfcTraceEventTypeTx, frame, parity, start, end);
}

// Sets trace_rx_start and trace_rx_end. RXS and the end shared one IRQ edge, stamped at RXS: the
// end can only be now. Returns whether both were measured
static bool nfc_trace_rx_span(Nfc* instance, FuriHalNfcEvent event) {
    if(instance->tech == NfcTechIso15693) {
        furi_hal_nfc_iso15693_listener_get_rx_time(
            &instance->trace_rx_start, &instance->trace_rx_end);
        return true;
    }

    const bool shared_edge = event & FuriHalNfcEventRxStart;
    instance->trace_rx_end = shared_edge ? DWT->CYCCNT : nfc_trace_time(instance);
    // Texkom reports no RX start
    if(!instance->trace_rx_started) instance->trace_rx_start = instance->trace_rx_end;
    const bool timed = instance->trace_rx_started && !shared_edge;
    instance->trace_rx_started = false;
    return timed;
}

// The chip reads a 7-bit frame as 8 bits, bit 8 = 0: only its duration tells, when timed
static bool nfc_trace_short_frame(uint8_t command, bool timed, uint32_t duration) {
    if(command & 0x80U) return false;
    if(command == NFC_TRACE_REQA || command == NFC_TRACE_WUPA ||
       command == NFC_TRACE_MAGIC_WUPC1 || command == NFC_TRACE_GDM_WUPC1) {
        return true;
    }
    return timed && duration >= NFC_TRACE_SHORT_FRAME_MIN_CYCLES &&
           duration < NFC_TRACE_SHORT_FRAME_MAX_CYCLES;
}

static void nfc_trace_rx_unanswered(Nfc* instance, FuriHalNfcEvent event) {
    const bool timed = nfc_trace_rx_span(instance, event);
    uint8_t data[NFC_MAX_BUFFER_SIZE];
    size_t bits = 0;
    if(furi_hal_nfc_listener_rx(data, sizeof(data), &bits) != FuriHalNfcErrorNone) return;
    const uint32_t duration = instance->trace_rx_end - instance->trace_rx_start;
    if(bits == BITS_IN_BYTE && nfc_trace_short_frame(data[0], timed, duration)) {
        bits = BITS_IN_BYTE - 1U;
    }
    bit_buffer_copy_bits(instance->trace_frame, data, bits);
    nfc_trace(
        instance,
        NfcTraceEventTypeRxUnanswered,
        instance->trace_frame,
        false,
        instance->trace_rx_start,
        instance->trace_rx_end);
}

typedef bool (*NfcWorkerPollerStateHandler)(Nfc* instance);

static const FuriHalNfcTech nfc_tech_table[NfcModeNum][NfcTechNum] = {
    [NfcModePoller] =
        {
            [NfcTechIso14443a] = FuriHalNfcTechIso14443a,
            [NfcTechIso14443b] = FuriHalNfcTechIso14443b,
            [NfcTechIso15693] = FuriHalNfcTechIso15693,
            [NfcTechFelica] = FuriHalNfcTechFelica,
            [NfcTechTexkom] = FuriHalNfcTechTexkom,
        },
    [NfcModeListener] =
        {
            [NfcTechIso14443a] = FuriHalNfcTechIso14443a,
            [NfcTechIso14443b] = FuriHalNfcTechInvalid,
            [NfcTechIso15693] = FuriHalNfcTechIso15693,
            [NfcTechFelica] = FuriHalNfcTechFelica,
            [NfcTechTexkom] = FuriHalNfcTechTexkom,
        },
};

static NfcError nfc_process_hal_error(FuriHalNfcError error) {
    NfcError ret = NfcErrorNone;

    switch(error) {
    case FuriHalNfcErrorNone:
        ret = NfcErrorNone;
        break;
    case FuriHalNfcErrorIncompleteFrame:
        ret = NfcErrorIncompleteFrame;
        break;
    case FuriHalNfcErrorDataFormat:
        ret = NfcErrorDataFormat;
        break;

    default:
        ret = NfcErrorInternal;
    }

    return ret;
}

static int32_t nfc_worker_listener(void* context) {
    furi_assert(context);

    Nfc* instance = context;
    furi_assert(instance->callback);
    furi_assert(instance->config_state == NfcConfigurationStateDone);

    instance->state = NfcStateRunning;

    furi_hal_nfc_event_start();
    furi_hal_nfc_iso14443a_listener_set_raw_rx_parity(
        instance->trace_callback && (instance->trace_flags & NfcTraceFlagIso14443aRawRxParity));
    furi_hal_nfc_iso14443a_listener_set_unanswered_rx(instance->trace_callback != NULL);

    NfcEventData event_data = {};
    event_data.buffer = bit_buffer_alloc(NFC_MAX_BUFFER_SIZE);
    NfcEvent nfc_event = {.data = event_data};
    NfcCommand command = NfcCommandContinue;

    while(true) {
        FuriHalNfcEvent event = furi_hal_nfc_listener_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
        if(instance->trace_callback && (event & FuriHalNfcEventRxStart)) {
            instance->trace_rx_start = nfc_trace_time(instance);
            instance->trace_rx_started = true;
        }
        if(event & FuriHalNfcEventAbortRequest) {
            nfc_event.type = NfcEventTypeUserAbort;
            instance->callback(nfc_event, instance->context);
            break;
        }
        if(event & FuriHalNfcEventFieldOn) {
            nfc_event.type = NfcEventTypeFieldOn;
            instance->callback(nfc_event, instance->context);
        }
        if(event & FuriHalNfcEventRxUnanswered) {
            nfc_trace_rx_unanswered(instance, event);
        }
        if(event & FuriHalNfcEventFieldOff) {
            nfc_event.type = NfcEventTypeFieldOff;
            instance->callback(nfc_event, instance->context);
            furi_hal_nfc_listener_idle();
        }
        if(event & FuriHalNfcEventListenerActive) {
            if(instance->trace_callback && instance->trace_col_res_len) {
                const uint32_t activated = furi_hal_nfc_get_irq_timestamp();
                bit_buffer_copy_bytes(
                    instance->trace_frame, instance->trace_col_res, instance->trace_col_res_len);
                nfc_trace(
                    instance,
                    NfcTraceEventTypeActivated,
                    instance->trace_frame,
                    false,
                    activated,
                    activated);
            }
            nfc_event.type = NfcEventTypeListenerActivated;
            instance->callback(nfc_event, instance->context);
        }
        if(event & FuriHalNfcEventListenerTick) {
            nfc_event.type = NfcEventTypeListenerTick;
            instance->callback(nfc_event, instance->context);
        }
        if(event & FuriHalNfcEventRxEnd) {
            furi_hal_nfc_timer_block_tx_start(instance->fdt_listen_fc);

            nfc_event.type = NfcEventTypeRxEnd;
            const FuriHalNfcError rx_error = furi_hal_nfc_listener_rx(
                instance->rx_buffer, sizeof(instance->rx_buffer), &instance->rx_bits);
            if(instance->trace_callback) nfc_trace_rx_span(instance, event);
            if(rx_error != FuriHalNfcErrorNone) {
                // rx_buffer still holds the previous frame. With a field drop in the batch the
                // empty FIFO is expected and the FieldOff branch above already idled the card
                if(!(event & FuriHalNfcEventFieldOff)) {
                    furi_hal_nfc_listener_enable_rx();
                    FURI_LOG_W(TAG, "Listener rx error %d", rx_error);
                }
                continue;
            }
            const bool with_parity = furi_hal_nfc_iso14443a_listener_is_raw_rx_parity() &&
                                     instance->rx_bits > BITS_IN_BYTE &&
                                     (instance->rx_bits % (BITS_IN_BYTE + 1)) == 0;
            nfc_rx_decode(instance, event_data.buffer, with_parity);
            if(instance->trace_callback) {
                instance->trace_rx_parity = with_parity;
                instance->trace_rx_pending = true;
            }
            command = instance->callback(nfc_event, instance->context);
            nfc_trace_flush_rx(instance);
            if(command == NfcCommandStop) {
                break;
            } else if(command == NfcCommandReset) {
                furi_hal_nfc_listener_enable_rx();
            } else if(command == NfcCommandSleep) {
                furi_hal_nfc_listener_idle();
            } else if(command == NfcCommandHalt) {
                // A field drop in the same batch already reset the card: stay IDLE
                if(event & FuriHalNfcEventFieldOff) {
                    furi_hal_nfc_listener_idle();
                } else {
                    furi_hal_nfc_listener_sleep();
                }
            }
        }
    }

    furi_hal_nfc_iso14443a_listener_set_raw_rx_parity(false);
    furi_hal_nfc_iso14443a_listener_set_unanswered_rx(false);
    furi_hal_nfc_reset_mode();
    instance->config_state = NfcConfigurationStateIdle;

    bit_buffer_free(event_data.buffer);
    furi_hal_nfc_low_power_mode_start();
    return 0;
}

bool nfc_worker_poller_start_handler(Nfc* instance) {
    furi_hal_nfc_poller_field_on();
    if(instance->guard_time_us) {
        furi_hal_nfc_timer_block_tx_start_us(instance->guard_time_us);
        FuriHalNfcEvent event = furi_hal_nfc_poller_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
        furi_assert(event & FuriHalNfcEventTimerBlockTxExpired);
    }
    instance->poller_state = NfcPollerStateReady;

    return false;
}

bool nfc_worker_poller_ready_handler(Nfc* instance) {
    NfcCommand command = NfcCommandContinue;

    NfcEvent event = {.type = NfcEventTypePollerReady};
    command = instance->callback(event, instance->context);
    if(command == NfcCommandReset) {
        instance->poller_state = NfcPollerStateReset;
    } else if(command == NfcCommandStop) {
        instance->poller_state = NfcPollerStateStop;
    }

    return false;
}

bool nfc_worker_poller_reset_handler(Nfc* instance) {
    furi_hal_nfc_low_power_mode_start();
    furi_delay_ms(100);
    furi_hal_nfc_low_power_mode_stop();
    instance->poller_state = NfcPollerStateStart;

    return false;
}

bool nfc_worker_poller_stop_handler(Nfc* instance) {
    furi_hal_nfc_reset_mode();
    instance->config_state = NfcConfigurationStateIdle;

    furi_hal_nfc_low_power_mode_start();
    // Wait after field is off some time to reset tag power
    furi_delay_ms(10);
    instance->poller_state = NfcPollerStateStart;

    return true;
}

static const NfcWorkerPollerStateHandler nfc_worker_poller_state_handlers[NfcPollerStateNum] = {
    [NfcPollerStateStart] = nfc_worker_poller_start_handler,
    [NfcPollerStateReady] = nfc_worker_poller_ready_handler,
    [NfcPollerStateReset] = nfc_worker_poller_reset_handler,
    [NfcPollerStateStop] = nfc_worker_poller_stop_handler,
};

static int32_t nfc_worker_poller(void* context) {
    furi_assert(context);

    Nfc* instance = context;
    furi_assert(instance->callback);
    instance->state = NfcStateRunning;
    instance->poller_state = NfcPollerStateStart;

    furi_hal_nfc_event_start();

    bool exit = false;
    while(!exit) {
        exit = nfc_worker_poller_state_handlers[instance->poller_state](instance);
    }

    return 0;
}

Nfc* nfc_alloc(void) {
    furi_check(furi_hal_nfc_acquire() == FuriHalNfcErrorNone);

    Nfc* instance = malloc(sizeof(Nfc));
    instance->state = NfcStateIdle;
    instance->comm_state = NfcCommStateIdle;
    instance->config_state = NfcConfigurationStateIdle;

    instance->worker_thread = furi_thread_alloc();
    furi_thread_set_name(instance->worker_thread, "NfcWorker");
    furi_thread_set_context(instance->worker_thread, instance);
    furi_thread_set_priority(instance->worker_thread, FuriThreadPriorityHighest);
    furi_thread_set_stack_size(instance->worker_thread, 8 * 1024);

    return instance;
}

void nfc_free(Nfc* instance) {
    furi_check(instance);
    furi_check(instance->state == NfcStateIdle);

    furi_thread_free(instance->worker_thread);
    if(instance->trace_frame) bit_buffer_free(instance->trace_frame);
    free(instance);

    furi_hal_nfc_release();
}

void nfc_config(Nfc* instance, NfcMode mode, NfcTech tech) {
    furi_check(instance);
    furi_check(mode < NfcModeNum);
    furi_check(tech < NfcTechNum);
    furi_check(instance->config_state == NfcConfigurationStateIdle);

    FuriHalNfcTech hal_tech = nfc_tech_table[mode][tech];
    if(hal_tech == FuriHalNfcTechInvalid) {
        furi_crash("Unsupported mode for given tech");
    }
    FuriHalNfcMode hal_mode = (mode == NfcModePoller) ? FuriHalNfcModePoller :
                                                        FuriHalNfcModeListener;
    furi_hal_nfc_low_power_mode_stop();
    furi_hal_nfc_set_mode(hal_mode, hal_tech);

    instance->mode = mode;
    instance->tech = tech;
    instance->trace_col_res_len = 0;
    instance->config_state = NfcConfigurationStateDone;
}

void nfc_set_fdt_poll_fc(Nfc* instance, uint32_t fdt_poll_fc) {
    furi_check(instance);
    instance->fdt_poll_fc = fdt_poll_fc;
}

void nfc_set_fdt_listen_fc(Nfc* instance, uint32_t fdt_listen_fc) {
    furi_check(instance);
    instance->fdt_listen_fc = fdt_listen_fc;
}

void nfc_set_fdt_poll_poll_us(Nfc* instance, uint32_t fdt_poll_poll_us) {
    furi_check(instance);
    instance->fdt_poll_poll_us = fdt_poll_poll_us;
}

void nfc_set_guard_time_us(Nfc* instance, uint32_t guard_time_us) {
    furi_check(instance);
    instance->guard_time_us = guard_time_us;
}

void nfc_set_mask_receive_time_fc(Nfc* instance, uint32_t mask_rx_time_fc) {
    furi_check(instance);
    instance->mask_rx_time_fc = mask_rx_time_fc;
}

void nfc_start(Nfc* instance, NfcEventCallback callback, void* context) {
    furi_check(instance);
    furi_check(instance->worker_thread);
    furi_check(callback);
    furi_check(instance->config_state == NfcConfigurationStateDone);

    instance->callback = callback;
    instance->context = context;
    if(instance->mode == NfcModePoller) {
        furi_thread_set_callback(instance->worker_thread, nfc_worker_poller);
    } else {
        furi_thread_set_callback(instance->worker_thread, nfc_worker_listener);
    }
    instance->comm_state = NfcCommStateIdle;
    furi_thread_start(instance->worker_thread);
}

void nfc_stop(Nfc* instance) {
    furi_check(instance);
    furi_check(instance->state == NfcStateRunning);

    if(instance->mode == NfcModeListener) {
        furi_hal_nfc_abort();
    }
    furi_thread_join(instance->worker_thread);

    instance->state = NfcStateIdle;
}

void nfc_set_trace_callback(
    Nfc* instance,
    uint32_t flags,
    NfcTraceCallback callback,
    void* context) {
    furi_check(instance);
    furi_check(instance->state == NfcStateIdle);

    instance->trace_flags = flags;
    instance->trace_callback = callback;
    instance->trace_context = context;
    if(callback && !instance->trace_frame) {
        instance->trace_frame = bit_buffer_alloc(NFC_MAX_BUFFER_SIZE);
    } else if(!callback && instance->trace_frame) {
        bit_buffer_free(instance->trace_frame);
        instance->trace_frame = NULL;
    }
}

NfcError nfc_listener_tx(Nfc* instance, const BitBuffer* tx_buffer) {
    furi_check(instance);
    furi_check(tx_buffer);

    NfcError ret = NfcErrorNone;

    while(furi_hal_nfc_timer_block_tx_is_running()) {
    }

    const uint32_t start = DWT->CYCCNT;
    FuriHalNfcError error =
        furi_hal_nfc_listener_tx(bit_buffer_get_data(tx_buffer), bit_buffer_get_size(tx_buffer));
    if(error != FuriHalNfcErrorNone) {
        FURI_LOG_D(TAG, "Failed in listener TX");
        ret = nfc_process_hal_error(error);
    } else if(instance->trace_callback) {
        nfc_trace_tx(instance, tx_buffer, false, start, nfc_trace_tx_end(instance, start));
    }

    return ret;
}

static NfcError nfc_poller_trx_state_machine(Nfc* instance, uint32_t fwt_fc) {
    FuriHalNfcEvent event = 0;
    NfcError error = NfcErrorNone;

    while(true) {
        event = furi_hal_nfc_poller_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
        if(event & FuriHalNfcEventTimerBlockTxExpired) {
            if(instance->comm_state == NfcCommStateWaitBlockTxTimer) {
                instance->comm_state = NfcCommStateReadyTx;
            }
        }
        if(event & FuriHalNfcEventTxEnd) {
            if(instance->comm_state == NfcCommStateWaitTxEnd) {
                if(fwt_fc) {
                    furi_hal_nfc_timer_fwt_start(fwt_fc);
                }
                furi_hal_nfc_timer_block_tx_start_us(instance->fdt_poll_poll_us);
                instance->comm_state = NfcCommStateWaitRxStart;
            }
        }
        if(event & FuriHalNfcEventRxStart) {
            if(instance->comm_state == NfcCommStateWaitRxStart) {
                furi_hal_nfc_timer_block_tx_stop();
                furi_hal_nfc_timer_fwt_stop();
                instance->comm_state = NfcCommStateWaitRxEnd;
            }
        }
        if(event & FuriHalNfcEventRxEnd) {
            furi_hal_nfc_timer_block_tx_start(instance->fdt_poll_fc);
            furi_hal_nfc_timer_fwt_stop();
            instance->comm_state = NfcCommStateWaitBlockTxTimer;
            break;
        }
        if(event & FuriHalNfcEventTimerFwtExpired) {
            if(instance->comm_state == NfcCommStateWaitRxStart) {
                error = NfcErrorTimeout;
                FURI_LOG_D(TAG, "FWT Timeout");
                if(furi_hal_nfc_timer_block_tx_is_running()) {
                    instance->comm_state = NfcCommStateWaitBlockTxTimer;
                } else {
                    instance->comm_state = NfcCommStateReadyTx;
                }
                break;
            }
        }
    }

    return error;
}

NfcError nfc_iso14443a_poller_trx_custom_parity(
    Nfc* instance,
    const BitBuffer* tx_buffer,
    BitBuffer* rx_buffer,
    uint32_t fwt) {
    furi_check(instance);
    furi_check(tx_buffer);
    furi_check(rx_buffer);

    furi_check(instance->poller_state == NfcPollerStateReady);

    NfcError ret = NfcErrorNone;
    FuriHalNfcError error = FuriHalNfcErrorNone;
    do {
        furi_hal_nfc_trx_reset();
        while(furi_hal_nfc_timer_block_tx_is_running()) {
            FuriHalNfcEvent event =
                furi_hal_nfc_poller_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
            if(event & FuriHalNfcEventTimerBlockTxExpired) break;
        }
        bit_buffer_write_bytes_with_parity(
            tx_buffer, instance->tx_buffer, sizeof(instance->tx_buffer), &instance->tx_bits);
        error =
            furi_hal_nfc_iso14443a_poller_tx_custom_parity(instance->tx_buffer, instance->tx_bits);
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller TX");
            ret = nfc_process_hal_error(error);
            break;
        }
        instance->comm_state = NfcCommStateWaitTxEnd;
        ret = nfc_poller_trx_state_machine(instance, fwt);
        if(ret != NfcErrorNone) {
            FURI_LOG_T(TAG, "Failed TRX state machine");
            break;
        }

        error = furi_hal_nfc_poller_rx(
            instance->rx_buffer, sizeof(instance->rx_buffer), &instance->rx_bits);
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller RX");
            ret = nfc_process_hal_error(error);
            break;
        }
        if(instance->rx_bits >= 9) {
            if((instance->rx_bits % 9) != 0) {
                ret = NfcErrorDataFormat;
                break;
            }
        }

        bit_buffer_copy_bytes_with_parity(rx_buffer, instance->rx_buffer, instance->rx_bits);
    } while(false);

    return ret;
}

NfcError
    nfc_poller_trx(Nfc* instance, const BitBuffer* tx_buffer, BitBuffer* rx_buffer, uint32_t fwt) {
    furi_check(instance);
    furi_check(tx_buffer);
    furi_check(rx_buffer);

    furi_check(instance->poller_state == NfcPollerStateReady);

    NfcError ret = NfcErrorNone;
    FuriHalNfcError error = FuriHalNfcErrorNone;
    do {
        furi_hal_nfc_trx_reset();
        while(furi_hal_nfc_timer_block_tx_is_running()) {
            FuriHalNfcEvent event =
                furi_hal_nfc_poller_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
            if(event & FuriHalNfcEventTimerBlockTxExpired) break;
        }
        error =
            furi_hal_nfc_poller_tx(bit_buffer_get_data(tx_buffer), bit_buffer_get_size(tx_buffer));
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller TX");
            ret = nfc_process_hal_error(error);
            break;
        }
        instance->comm_state = NfcCommStateWaitTxEnd;
        ret = nfc_poller_trx_state_machine(instance, fwt);
        if(ret != NfcErrorNone) {
            FURI_LOG_T(TAG, "Failed TRX state machine");
            break;
        }

        error = furi_hal_nfc_poller_rx(
            instance->rx_buffer, sizeof(instance->rx_buffer), &instance->rx_bits);
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller RX");
            ret = nfc_process_hal_error(error);
            break;
        }

        // The HAL stages up to sizeof(instance->rx_buffer) while the caller sizes rx_buffer for
        // the reply it expects, and nothing ties those two together. Protocols that exchange
        // frames through iso14443_3a_poller_send_standard_frame() are told about this with
        // Iso14443_3aErrorBufferOverflow; the ones that come straight through here would instead
        // abort inside bit_buffer_copy_bits(). Since this is public API and a caller may
        // legitimately offer a smaller buffer, report it - same reasoning, and the same
        // resolution, as nfc_texkom_poller_rx() below.
        if(instance->rx_bits > bit_buffer_get_capacity_bytes(rx_buffer) * BITS_IN_BYTE) {
            FURI_LOG_E(TAG, "Response of %zu bits does not fit the buffer", instance->rx_bits);
            ret = NfcErrorInternal;
            break;
        }

        bit_buffer_copy_bits(rx_buffer, instance->rx_buffer, instance->rx_bits);
    } while(false);

    return ret;
}

NfcError nfc_iso14443a_listener_set_col_res_data(
    Nfc* instance,
    uint8_t* uid,
    uint8_t uid_len,
    uint8_t* atqa,
    uint8_t sak) {
    return nfc_iso14443a_listener_set_col_res_data_ex(instance, uid, uid_len, atqa, sak, 0);
}

NfcError nfc_iso14443a_listener_set_col_res_data_ex(
    Nfc* instance,
    uint8_t* uid,
    uint8_t uid_len,
    uint8_t* atqa,
    uint8_t sak,
    uint8_t sak_cl1) {
    furi_check(instance);

    FuriHalNfcError error =
        furi_hal_nfc_iso14443a_listener_set_col_res_data_ex(uid, uid_len, atqa, sak, sak_cl1);
    instance->comm_state = NfcCommStateIdle;

    // Kept for the trace, as the chip answers anticollision by itself. It sends 4 or 7 UID bytes:
    // the HAL loads any length but 4 in 7-byte mode
    const size_t sent_len = (uid_len == 4U) ? 4U : 7U;
    if(error == FuriHalNfcErrorNone && uid_len >= sent_len) {
        memcpy(instance->trace_col_res, uid, sent_len);
        memcpy(&instance->trace_col_res[sent_len], atqa, 2);
        instance->trace_col_res[sent_len + 2] = sak;
        instance->trace_col_res_len = sent_len + 3U;
    }
    return nfc_process_hal_error(error);
}

NfcError nfc_iso14443a_poller_trx_short_frame(
    Nfc* instance,
    NfcIso14443aShortFrame frame,
    BitBuffer* rx_buffer,
    uint32_t fwt) {
    furi_check(instance);
    furi_check(rx_buffer);

    FuriHalNfcaShortFrame short_frame = (frame == NfcIso14443aShortFrameAllReqa) ?
                                            FuriHalNfcaShortFrameAllReq :
                                            FuriHalNfcaShortFrameSensReq;

    furi_check(instance->poller_state == NfcPollerStateReady);

    NfcError ret = NfcErrorNone;
    FuriHalNfcError error = FuriHalNfcErrorNone;
    do {
        furi_hal_nfc_trx_reset();
        while(furi_hal_nfc_timer_block_tx_is_running()) {
            FuriHalNfcEvent event =
                furi_hal_nfc_poller_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
            if(event & FuriHalNfcEventTimerBlockTxExpired) break;
        }
        error = furi_hal_nfc_iso14443a_poller_trx_short_frame(short_frame);
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller TX");
            ret = nfc_process_hal_error(error);
            break;
        }
        instance->comm_state = NfcCommStateWaitTxEnd;
        ret = nfc_poller_trx_state_machine(instance, fwt);
        if(ret != NfcErrorNone) {
            FURI_LOG_T(TAG, "Failed TRX state machine");
            break;
        }

        error = furi_hal_nfc_poller_rx(
            instance->rx_buffer, sizeof(instance->rx_buffer), &instance->rx_bits);
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller RX");
            ret = nfc_process_hal_error(error);
            break;
        }

        bit_buffer_copy_bits(rx_buffer, instance->rx_buffer, instance->rx_bits);
    } while(false);

    return ret;
}

NfcError nfc_iso14443a_poller_trx_sdd_frame(
    Nfc* instance,
    const BitBuffer* tx_buffer,
    BitBuffer* rx_buffer,
    uint32_t fwt) {
    furi_check(instance);
    furi_check(tx_buffer);
    furi_check(rx_buffer);

    furi_check(instance->poller_state == NfcPollerStateReady);

    NfcError ret = NfcErrorNone;
    FuriHalNfcError error = FuriHalNfcErrorNone;
    do {
        furi_hal_nfc_trx_reset();
        while(furi_hal_nfc_timer_block_tx_is_running()) {
            FuriHalNfcEvent event =
                furi_hal_nfc_poller_wait_event(FURI_HAL_NFC_EVENT_WAIT_FOREVER);
            if(event & FuriHalNfcEventTimerBlockTxExpired) break;
        }
        error = furi_hal_nfc_iso14443a_tx_sdd_frame(
            bit_buffer_get_data(tx_buffer), bit_buffer_get_size(tx_buffer));
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller TX");
            ret = nfc_process_hal_error(error);
            break;
        }
        instance->comm_state = NfcCommStateWaitTxEnd;
        ret = nfc_poller_trx_state_machine(instance, fwt);
        if(ret != NfcErrorNone) {
            FURI_LOG_T(TAG, "Failed TRX state machine");
            break;
        }

        error = furi_hal_nfc_poller_rx(
            instance->rx_buffer, sizeof(instance->rx_buffer), &instance->rx_bits);
        if(error != FuriHalNfcErrorNone) {
            FURI_LOG_D(TAG, "Failed in poller RX");
            ret = nfc_process_hal_error(error);
            break;
        }

        bit_buffer_copy_bits(rx_buffer, instance->rx_buffer, instance->rx_bits);
    } while(false);

    return ret;
}

bool nfc_iso14443a_listener_is_woken_from_halt(Nfc* instance) {
    furi_check(instance);

    return furi_hal_nfc_iso14443a_listener_is_woken_from_halt();
}

NfcError nfc_iso14443a_listener_tx_custom_parity(Nfc* instance, const BitBuffer* tx_buffer) {
    furi_check(instance);
    furi_check(tx_buffer);

    NfcError ret = NfcErrorNone;
    FuriHalNfcError error = FuriHalNfcErrorNone;

    const uint8_t* tx_data = bit_buffer_get_data(tx_buffer);
    const uint8_t* tx_parity = bit_buffer_get_parity(tx_buffer);
    size_t tx_bits = bit_buffer_get_size(tx_buffer);

    // Sent synchronously in transparent mode, with no TXE IRQ to timestamp
    const uint32_t start = DWT->CYCCNT;
    error = furi_hal_nfc_iso14443a_listener_tx_custom_parity(tx_data, tx_parity, tx_bits);
    const uint32_t end = DWT->CYCCNT - NFC_TRACE_TRANSPARENT_TX_LEAD;
    ret = nfc_process_hal_error(error);
    if(ret == NfcErrorNone && instance->trace_callback) {
        nfc_trace_tx(instance, tx_buffer, true, start, end);
    }

    return ret;
}

NfcError nfc_iso15693_listener_tx_sof(Nfc* instance) {
    furi_check(instance);

    while(furi_hal_nfc_timer_block_tx_is_running()) {
    }

    FuriHalNfcError error = furi_hal_nfc_iso15693_listener_tx_sof();
    NfcError ret = nfc_process_hal_error(error);

    return ret;
}

NfcError nfc_felica_listener_set_sensf_res_data(
    Nfc* instance,
    const uint8_t* idm,
    const uint8_t idm_len,
    const uint8_t* pmm,
    const uint8_t pmm_len,
    const uint16_t sys_code) {
    furi_check(instance);

    FuriHalNfcError error =
        furi_hal_nfc_felica_listener_set_sensf_res_data(idm, idm_len, pmm, pmm_len, sys_code);
    instance->comm_state = NfcCommStateIdle;
    return nfc_process_hal_error(error);
}

void nfc_felica_listener_timer_anticol_start(Nfc* instance, uint8_t target_time_slot) {
    furi_check(instance);

    furi_hal_nfc_timer_block_tx_start(
        NFC_FELICA_LISTENER_RESPONSE_TIME_A_FC +
        target_time_slot * NFC_FELICA_LISTENER_RESPONSE_TIME_B_FC);
}

void nfc_felica_listener_timer_anticol_stop(Nfc* instance) {
    furi_check(instance);

    if(furi_hal_nfc_timer_block_tx_is_running()) {
        furi_hal_nfc_timer_block_tx_stop();
    }
}

NfcError nfc_texkom_poller_rx(Nfc* instance, BitBuffer* rx_buffer) {
    furi_check(instance);
    furi_check(rx_buffer);
    furi_check(instance->mode == NfcModePoller);
    furi_check(instance->poller_state == NfcPollerStateReady);

    const FuriHalNfcError error = furi_hal_nfc_poller_rx(
        instance->rx_buffer, sizeof(instance->rx_buffer), &instance->rx_bits);

    if(error == FuriHalNfcErrorCommunicationTimeout) {
        // Nothing modulated the field within the listening window, which for a tag that talks
        // unprompted just means there is none in range.
        return NfcErrorTimeout;
    } else if(error != FuriHalNfcErrorNone) {
        FURI_LOG_D(TAG, "Failed in Texkom poller RX");
        return nfc_process_hal_error(error);
    }

    // The in-tree caller sizes rx_buffer to TEXKOM_TK13_INTERVALS, which is also the HAL's own
    // cap (FURI_HAL_NFC_TEXKOM_MAX_GAPS), so this cannot fire today. It is here because those two
    // live in different layers with nothing tying them together, and because this is public API a
    // caller may legitimately offer a smaller buffer - better an error than a crash inside
    // bit_buffer_copy_bits().
    if(instance->rx_bits > bit_buffer_get_capacity_bytes(rx_buffer) * BITS_IN_BYTE) {
        FURI_LOG_E(TAG, "Texkom capture of %zu bits does not fit the buffer", instance->rx_bits);
        return NfcErrorInternal;
    }

    bit_buffer_copy_bits(rx_buffer, instance->rx_buffer, instance->rx_bits);

    return NfcErrorNone;
}

#endif // FW_CFG_unit_tests
