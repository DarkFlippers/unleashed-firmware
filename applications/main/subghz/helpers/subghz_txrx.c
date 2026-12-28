#include "subghz_txrx_i.h" // IWYU pragma: keep

#include <lib/subghz/protocols/protocol_items.h>
#include <applications/drivers/subghz/cc1101_ext/cc1101_ext_interconnect.h>
#include <lib/subghz/devices/cc1101_int/cc1101_int_interconnect.h>
#include <lib/subghz/blocks/custom_btn.h>
#include <lib/subghz/blocks/generic.h>
#include <lib/subghz/protocols/bin_raw.h>
#include <lib/subghz/protocols/keeloq.h>
#include <lib/subghz/protocols/hormann.h>
#include <lib/subghz/protocols/came_twee.h>
#include <lib/subghz/protocols/nice_flor_s.h>

#define TAG "SubGhzTxRx"

//A probe for a module that is not there blocks for ~300ms: the OTG rail has to
//settle before the driver can even ask, and the ask then runs out its own bus
//timeout. Bound how often that is worth paying
#define SUBGHZ_RADIO_DEVICE_PROBE_PERIOD_MS 5000UL

// Free block a send needs once the encoder is allocated: the driver's buffer, the same size for
// the external module, and a name the encoder may keep. All else it reads is freed by then
#define SUBGHZ_TX_RADIO_BLOCK (FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * sizeof(uint32_t) + 64)

// An upload buffer has to come out of one block, and the five below are the only ones that
// need more than the default. RAW only gets the default: it takes its buffers later, when it
// reads the signal
static const struct {
    const char* name;
    uint16_t block;
} subghz_txrx_tx_block_table[] = {
    {SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME, 15360}, // 3648 timings, an O-Code cert press
    {SUBGHZ_PROTOCOL_BIN_RAW_NAME, 11008}, // 2560 timings and 512 bytes of data
    {SUBGHZ_PROTOCOL_KEELOQ_NAME, 8192}, // 1872 timings, a counter mode resync pack
    {SUBGHZ_PROTOCOL_HORMANN_HSM_NAME, 8192}, // 1850 timings
    {SUBGHZ_PROTOCOL_CAME_TWEE_NAME, 6656}, // 1536 timings
};

size_t subghz_txrx_tx_block_need(const char* protocol) {
    if(protocol != NULL) {
        for(size_t i = 0; i < COUNT_OF(subghz_txrx_tx_block_table); i++) {
            if(strcmp(protocol, subghz_txrx_tx_block_table[i].name) == 0) {
                return subghz_txrx_tx_block_table[i].block;
            }
        }
    }
    return SUBGHZ_TX_MIN_FREE_BLOCK_DEFAULT;
}

// An encoder wants its upload buffer in one piece, and a heap the history has cut into
// small pieces has none to give. So one block is held, sized to the widest protocol the
// history actually holds - a KeeLoq only session does not pay for Nice FloR-S - and handed
// back at send time, or lent to a feature plugin while nothing is sent
static void* subghz_txrx_tx_block = NULL;
static size_t subghz_txrx_tx_block_held = 0;
static size_t subghz_txrx_tx_block_wanted = 0;

void subghz_txrx_tx_block_drop(void) {
    free(subghz_txrx_tx_block);
    subghz_txrx_tx_block = NULL;
    subghz_txrx_tx_block_held = 0;
}

// A failed malloc ends in furi_check, so a block has to be known to fit first. The
// largest free block is reported with the allocator header counted in, and a request
// spends that header too, so the slack has to be what the header actually costs and
// no more: asking for more than that fails to take back the very block just freed
static bool subghz_txrx_tx_memory_available(size_t need) {
    return memmgr_heap_get_max_free_block() >= need + SUBGHZ_TX_BLOCK_OVERHEAD;
}

static bool subghz_txrx_tx_block_take(size_t need) {
    if((need == 0) || (subghz_txrx_tx_block != NULL)) return true;
    if(!subghz_txrx_tx_memory_available(need)) return false;
    subghz_txrx_tx_block = malloc(need);
    subghz_txrx_tx_block_held = need;
    return true;
}

void subghz_txrx_tx_block_take_back(void) {
    subghz_txrx_tx_block_take(subghz_txrx_tx_block_wanted);
}

size_t subghz_txrx_tx_block_size(void) {
    return subghz_txrx_tx_block_held;
}

void subghz_txrx_tx_block_shrink(size_t need) {
    subghz_txrx_tx_block_wanted = MIN(subghz_txrx_tx_block_wanted, need);
    if(need < subghz_txrx_tx_block_held) subghz_txrx_tx_block_reserve(need);
}

bool subghz_txrx_tx_block_reserve(size_t need) {
    if(subghz_txrx_tx_block_held == need) {
        subghz_txrx_tx_block_wanted = need;
        return true;
    }
    const size_t previous = subghz_txrx_tx_block_held;
    subghz_txrx_tx_block_drop();
    if(subghz_txrx_tx_block_take(need)) {
        subghz_txrx_tx_block_wanted = need;
        return true;
    }
    // Growing failed, so put back what was there rather than leave the history unguarded
    subghz_txrx_tx_block_take(previous);
    return false;
}

static void subghz_txrx_worker_pair_callback(void* context, bool level, uint32_t duration) {
    subghz_txrx_decode(context, level, duration);
}

static void subghz_txrx_worker_overrun_callback(void* context) {
    SubGhzTxRx* instance = context;
    subghz_receiver_reset(instance->receiver);
}

static void subghz_txrx_radio_device_power_on(SubGhzTxRx* instance) {
    UNUSED(instance);
    uint8_t attempts = 0;
    while(!furi_hal_power_is_otg_enabled() && attempts++ < 5) {
        furi_hal_power_enable_otg();
        //CC1101 power-up time
        furi_delay_ms(10);
    }
}

static void subghz_txrx_radio_device_power_off(SubGhzTxRx* instance) {
    UNUSED(instance);
    if(furi_hal_power_is_otg_enabled()) furi_hal_power_disable_otg();
}

SubGhzTxRx* subghz_txrx_alloc(void) {
    SubGhzTxRx* instance = malloc(sizeof(SubGhzTxRx));
    instance->transmitter = NULL;
    subghz_txrx_tx_block_reserve(SUBGHZ_TX_MIN_FREE_BLOCK_DEFAULT);
    instance->setting = subghz_setting_alloc();
    subghz_setting_load(instance->setting, EXT_PATH("subghz/assets/setting_user"));

    instance->air_time_us = 0;

    instance->preset = malloc(sizeof(SubGhzRadioPreset));
    instance->preset->name = furi_string_alloc();
    subghz_txrx_set_default_preset(instance, 0);

    instance->txrx_state = SubGhzTxRxStateSleep;

    subghz_txrx_hopper_set_state(instance, SubGhzHopperStateOFF);
    subghz_txrx_speaker_set_state(instance, SubGhzSpeakerStateDisable);
    subghz_txrx_set_debug_pin_state(instance, false);

    instance->worker = subghz_worker_alloc();
    instance->fff_data = flipper_format_string_alloc();
    instance->tx_from_internal_fff = false;

    instance->environment = subghz_environment_alloc();
    instance->is_database_loaded =
        subghz_environment_load_keystore(instance->environment, SUBGHZ_KEYSTORE_DIR_NAME);
    subghz_environment_load_keystore(instance->environment, SUBGHZ_KEYSTORE_DIR_USER_NAME);
    subghz_environment_set_alutech_at_4n_rainbow_table_file_name(
        instance->environment, SUBGHZ_ALUTECH_AT_4N_DIR_NAME);
    subghz_environment_set_nice_flor_s_rainbow_table_file_name(
        instance->environment, SUBGHZ_NICE_FLOR_S_DIR_NAME);
    subghz_environment_set_protocol_registry(
        instance->environment, (void*)&subghz_protocol_registry);
    instance->receiver = subghz_receiver_alloc_init(instance->environment);

    subghz_worker_set_overrun_callback(instance->worker, subghz_txrx_worker_overrun_callback);
    subghz_worker_set_pair_callback(instance->worker, subghz_txrx_worker_pair_callback);
    subghz_worker_set_context(instance->worker, instance);

    //set default device External
    subghz_devices_init();
    instance->radio_device_type = SubGhzRadioDeviceTypeInternal;
    instance->radio_device_external_wanted = false;
    instance->radio_device_probe_tick = furi_get_tick();
    instance->radio_device_type =
        subghz_txrx_radio_device_set(instance, SubGhzRadioDeviceTypeExternalCC1101);

    return instance;
}

void subghz_txrx_free(SubGhzTxRx* instance) {
    furi_assert(instance);

    subghz_txrx_tx_block_wanted = 0;
    subghz_txrx_tx_block_drop();

    if(instance->radio_device_type != SubGhzRadioDeviceTypeInternal) {
        subghz_txrx_radio_device_power_off(instance);
        subghz_devices_end(instance->radio_device);
    }

    subghz_devices_deinit();

    subghz_worker_free(instance->worker);
    subghz_receiver_free(instance->receiver);
    subghz_environment_free(instance->environment);
    flipper_format_free(instance->fff_data);
    furi_string_free(instance->preset->name);
    subghz_setting_free(instance->setting);

    free(instance->preset);
    free(instance);
}

bool subghz_txrx_is_database_loaded(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->is_database_loaded;
}

void subghz_txrx_set_preset(
    SubGhzTxRx* instance,
    const char* preset_name,
    uint32_t frequency,
    uint8_t* preset_data,
    size_t preset_data_size) {
    furi_assert(instance);
    furi_string_set(instance->preset->name, preset_name);

    SubGhzRadioPreset* preset = instance->preset;
    preset->frequency = frequency;
    preset->data = preset_data;
    preset->data_size = preset_data_size;
}

uint8_t*
    subghz_txrx_set_tx_power(uint8_t* preset_data, size_t preset_data_size, uint8_t tx_power) {
#define PRESET_POWER_OFFSET_FM 8
#define PRESET_POWER_OFFSET_AM 7
#define TX_PATABLE_OFFSET_AM   8
#define TX_PATABLE_COUNT       17

    //I had to skip the +10dBM and -6dBm Values, use only ones AM/FM have in common.
    //Highest Value is 12dBm for AM, 10 for FM. So Menu needs to reflect that.
    const uint8_t tx_pa_table[TX_PATABLE_COUNT] = {
        0,
        0xC0, //12dBm
        0xCD, //7dBm
        0x86, //5dBm
        0x50, //0dBm
        0x26, // -10dBm
        0x1D, // -15dBm
        0x17, //-20dBm
        0x03, //-30dBm
        0xC0, // 10dBm
        0xC8, //7dBm
        0x84, //5dBm
        0x60, //0dBm
        0x34, //-10dBm
        0x1D, //-15dBm
        0x0E, // -20dBm
        0x12, //-30dBm
    };

    //Grab the AM and FM byte now, so we can do proper checks.
    uint8_t fm_byte = preset_data[preset_data_size - PRESET_POWER_OFFSET_FM];
    uint8_t am_byte = preset_data[preset_data_size - PRESET_POWER_OFFSET_AM];

    //Set the TX Power Here in the CC1101 register...

    //If we have both bytes 1st bytes set or none, this isnt a preset we can deal with here.
    if(fm_byte && !am_byte) {
        //Use FM Table
        if(tx_power) {
            preset_data[preset_data_size - PRESET_POWER_OFFSET_FM] =
                tx_pa_table[TX_PATABLE_OFFSET_AM + tx_power];
        } else {
            preset_data[preset_data_size - PRESET_POWER_OFFSET_FM] =
                tx_pa_table[1]; //Max Power 0xC0 10dBm
        }
    } else if(am_byte && !fm_byte) {
        //Use AM Table
        if(tx_power) {
            preset_data[preset_data_size - PRESET_POWER_OFFSET_AM] = tx_pa_table[tx_power];
        } else {
            preset_data[preset_data_size - PRESET_POWER_OFFSET_AM] =
                tx_pa_table[1]; //Max Power 0xC0 12dBm
        }
    }

    //Pass back the preset_so we can call one liners.
    return preset_data;
}

const char* subghz_txrx_get_preset_name(SubGhzTxRx* instance, const char* preset) {
    UNUSED(instance);
    const char* preset_name = "";
    if(!strcmp(preset, "FuriHalSubGhzPresetOok270Async")) {
        preset_name = "AM270";
    } else if(!strcmp(preset, "FuriHalSubGhzPresetOok650Async")) {
        preset_name = "AM650";
    } else if(!strcmp(preset, "FuriHalSubGhzPreset2FSKDev238Async")) {
        preset_name = "FM238";
    } else if(!strcmp(preset, "FuriHalSubGhzPreset2FSKDev12KAsync")) {
        preset_name = "FM12K";
    } else if(!strcmp(preset, "FuriHalSubGhzPreset2FSKDev476Async")) {
        preset_name = "FM476";
    } else if(!strcmp(preset, "FuriHalSubGhzPresetCustom")) {
        preset_name = "CUSTOM";
    } else {
        FURI_LOG_E(TAG, "Unknown preset");
    }
    return preset_name;
}

SubGhzRadioPreset subghz_txrx_get_preset(SubGhzTxRx* instance) {
    furi_assert(instance);
    return *instance->preset;
}

void subghz_txrx_get_frequency_and_modulation(
    SubGhzTxRx* instance,
    FuriString* frequency,
    FuriString* modulation,
    bool long_name) {
    furi_assert(instance);
    SubGhzRadioPreset* preset = instance->preset;
    if(frequency != NULL) {
        furi_string_printf(
            frequency,
            "%03ld.%02ld",
            preset->frequency / 1000000 % 1000,
            preset->frequency / 10000 % 100);
    }
    if(modulation != NULL) {
        if(long_name) {
            furi_string_printf(modulation, "%s", furi_string_get_cstr(preset->name));
        } else {
            furi_string_printf(modulation, "%.2s", furi_string_get_cstr(preset->name));
        }
    }
}

//Common tail of both polls: re-run set(), which is the only thing that actually
//self-tests a module, and report whether that moved us to a different radio
static bool subghz_txrx_radio_device_probe(SubGhzTxRx* instance) {
    //Stamped on every probe, cheap path included, so a module that just dropped out
    //is not hunted for again on the next trip through the menu
    instance->radio_device_probe_tick = furi_get_tick();
    const SubGhzRadioDeviceType was = instance->radio_device_type;
    if(subghz_txrx_radio_device_set(instance, SubGhzRadioDeviceTypeExternalCC1101) == was) {
        return false;
    }
    FURI_LOG_I(TAG, "Radio device is now %s", subghz_txrx_radio_device_get_name(instance));
    return true;
}

//Shared entry conditions: swapping devices under a running worker would strand it on
//the old one, and a user who asked for the internal radio is not to be second-guessed
static bool subghz_txrx_radio_device_poll_possible(SubGhzTxRx* instance) {
    if(instance->txrx_state != SubGhzTxRxStateIDLE &&
       instance->txrx_state != SubGhzTxRxStateSleep) {
        return false;
    }
    return instance->radio_device_external_wanted;
}

bool subghz_txrx_radio_device_poll(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(!subghz_txrx_radio_device_poll_possible(instance)) return false;
    //Checking the module we are already on costs one 2-byte status read. Searching for
    //one that is not attached costs a power cycle of the OTG rail and the driver's own
    //timeout, so it stays out of here and lives in poll_reacquire()
    if(instance->radio_device_type != SubGhzRadioDeviceTypeExternalCC1101) return false;
    //a status read separates a live module from one that was pulled
    if(subghz_devices_is_connect(instance->radio_device)) return false;

    return subghz_txrx_radio_device_probe(instance);
}

bool subghz_txrx_radio_device_poll_reacquire(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(!subghz_txrx_radio_device_poll_possible(instance)) return false;
    //already on the module: the cheap check is all that is left to do
    if(instance->radio_device_type == SubGhzRadioDeviceTypeExternalCC1101) {
        return subghz_txrx_radio_device_poll(instance);
    }
    //nothing attached last time we looked, so this is the expensive case: rate-limit it
    if(furi_get_tick() - instance->radio_device_probe_tick <
       furi_ms_to_ticks(SUBGHZ_RADIO_DEVICE_PROBE_PERIOD_MS)) {
        return false;
    }

    return subghz_txrx_radio_device_probe(instance);
}

bool subghz_txrx_radio_device_poll_active(SubGhzTxRx* instance) {
    furi_assert(instance);
    //nothing sane to do about a module that disappears mid-transmission
    if(instance->txrx_state == SubGhzTxRxStateTx) return false;
    if(instance->radio_device_type != SubGhzRadioDeviceTypeExternalCC1101) return false;
    //cheap gate: without it RX would be torn down and rebuilt on every tick
    if(subghz_devices_is_connect(instance->radio_device)) return false;

    //A module pulled out mid-RX reads back a steady -74 dBm rather than nothing, so
    //the screen keeps showing a receiver that looks healthier than an idle one
    const bool was_rx = (instance->txrx_state == SubGhzTxRxStateRx);
    subghz_txrx_stop(instance);
    const bool changed = subghz_txrx_radio_device_poll(instance);
    if(was_rx) {
        subghz_txrx_rx_start(instance);
    }
    return changed;
}

static void subghz_txrx_begin(SubGhzTxRx* instance, uint8_t* preset_data) {
    furi_assert(instance);
    //radio is stopped on every RX and TX start, so this is where a module that was
    //pulled since the last one gets noticed
    subghz_txrx_radio_device_poll(instance);
    subghz_devices_reset(instance->radio_device);
    subghz_devices_idle(instance->radio_device);
    subghz_devices_load_preset(instance->radio_device, FuriHalSubGhzPresetCustom, preset_data);
    instance->txrx_state = SubGhzTxRxStateIDLE;
}

static uint32_t subghz_txrx_rx(SubGhzTxRx* instance, uint32_t frequency) {
    furi_assert(instance);
    furi_assert(
        instance->txrx_state != SubGhzTxRxStateRx && instance->txrx_state != SubGhzTxRxStateSleep);

    subghz_devices_idle(instance->radio_device);

    uint32_t value = subghz_devices_set_frequency(instance->radio_device, frequency);
    subghz_devices_flush_rx(instance->radio_device);
    subghz_txrx_speaker_on(instance);

    subghz_devices_start_async_rx(
        instance->radio_device, subghz_worker_rx_callback, instance->worker);
    subghz_worker_start(instance->worker);
    instance->txrx_state = SubGhzTxRxStateRx;
    return value;
}

static void subghz_txrx_idle(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->txrx_state != SubGhzTxRxStateSleep) {
        subghz_devices_idle(instance->radio_device);
        subghz_txrx_speaker_off(instance);
        instance->txrx_state = SubGhzTxRxStateIDLE;
    }
}

static void subghz_txrx_rx_end(SubGhzTxRx* instance) {
    furi_assert(instance);
    furi_assert(instance->txrx_state == SubGhzTxRxStateRx);

    if(subghz_worker_is_running(instance->worker)) {
        subghz_worker_stop(instance->worker);
        subghz_devices_stop_async_rx(instance->radio_device);
    }
    subghz_devices_idle(instance->radio_device);
    subghz_txrx_speaker_off(instance);
    instance->txrx_state = SubGhzTxRxStateIDLE;
}

void subghz_txrx_sleep(SubGhzTxRx* instance) {
    furi_assert(instance);
    subghz_devices_sleep(instance->radio_device);
    instance->txrx_state = SubGhzTxRxStateSleep;
}

static bool subghz_txrx_tx(SubGhzTxRx* instance, uint32_t frequency) {
    furi_assert(instance);
    furi_assert(instance->txrx_state != SubGhzTxRxStateSleep);

    subghz_devices_idle(instance->radio_device);
    subghz_devices_set_frequency(instance->radio_device, frequency);

    bool ret = subghz_devices_set_tx(instance->radio_device);
    if(ret) {
        subghz_txrx_speaker_on(instance);
        instance->txrx_state = SubGhzTxRxStateTx;
    }

    return ret;
}

SubGhzTxRxStartTxState subghz_txrx_tx_start(SubGhzTxRx* instance, FlipperFormat* flipper_format) {
    furi_assert(instance);
    furi_assert(flipper_format);

    subghz_txrx_stop(instance);

    //Only a transmission of our own fff_data corresponds to subghz->file_path
    //and may be saved back after TX. History/RX signals (passed as a separate
    //flipper_format) must never trigger the save-back
    instance->tx_from_internal_fff = (flipper_format == instance->fff_data);

    SubGhzTxRxStartTxState ret = SubGhzTxRxStartTxStateErrorParserOthers;
    FuriString* temp_str = furi_string_alloc();
    do {
        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }
        if(!flipper_format_read_string(flipper_format, "Protocol", temp_str)) {
            FURI_LOG_E(TAG, "Missing Protocol");
            break;
        }
        SubGhzRadioPreset* preset = instance->preset;
        // Asked first: nobody may delete signals or move a rolling counter for a send that is
        // refused anyway. The driver of the external module does not block any frequency
        if((instance->radio_device_type == SubGhzRadioDeviceTypeInternal) && preset->frequency &&
           !furi_hal_subghz_is_tx_allowed(preset->frequency)) {
            FURI_LOG_E(TAG, "Only Rx");
            ret = SubGhzTxRxStartTxStateErrorOnlyRx;
            break;
        }
        // Hand the held block back so the encoder can take it, and measure after that: together
        // with free heap next to it, it can serve a wider protocol than it was held for
        subghz_txrx_tx_block_drop();
        ret = SubGhzTxRxStartTxStateOk;

        bool fits = subghz_txrx_tx_memory_available(
            subghz_txrx_tx_block_need(furi_string_get_cstr(temp_str)));
        if(fits) {
            instance->transmitter = subghz_transmitter_alloc_init(
                instance->environment, furi_string_get_cstr(temp_str));
            // The radio is asked for before the encoder reads the signal, as that can move a
            // rolling counter. KeeLoq and Alutech packs grow their buffer only after this
            fits = subghz_txrx_tx_memory_available(SUBGHZ_TX_RADIO_BLOCK);
        }

        if(!fits) {
            // Not an error line: "Delete old signals" can come through here once per signal
            FURI_LOG_D(TAG, "Not enough free heap");
            ret = SubGhzTxRxStartTxStateErrorNoMemory;
        } else if(instance->transmitter) {
            if(subghz_transmitter_deserialize(instance->transmitter, flipper_format) ==
               SubGhzProtocolStatusOk) {
                uint8_t* preset_data = NULL;
                if(strcmp(furi_string_get_cstr(preset->name), "") != 0) {
                    preset_data = subghz_setting_get_preset_data_by_name(
                        instance->setting, furi_string_get_cstr(preset->name));
                }
                if(preset_data != NULL) {
                    subghz_txrx_begin(instance, preset_data);
                    if(preset->frequency) {
                        if(!subghz_txrx_tx(instance, preset->frequency)) {
                            FURI_LOG_E(TAG, "Only Rx");
                            ret = SubGhzTxRxStartTxStateErrorOnlyRx;
                        }
                    } else {
                        ret = SubGhzTxRxStartTxStateErrorParserOthers;
                    }

                } else {
                    FURI_LOG_E(
                        TAG, "Unknown name preset \" %s \"", furi_string_get_cstr(preset->name));
                    ret = SubGhzTxRxStartTxStateErrorParserOthers;
                }

                if(ret == SubGhzTxRxStartTxStateOk) {
                    //Start TX
                    subghz_devices_start_async_tx(
                        instance->radio_device, subghz_transmitter_yield, instance->transmitter);
                }
            } else {
                ret = SubGhzTxRxStartTxStateErrorParserOthers;
            }
        } else {
            FURI_LOG_E(TAG, "Protocol \"%s\" has no encoder", furi_string_get_cstr(temp_str));
            ret = SubGhzTxRxStartTxStateErrorParserOthers;
        }
        if(ret != SubGhzTxRxStartTxStateOk) {
            if(instance->transmitter) {
                subghz_transmitter_free(instance->transmitter);
                instance->transmitter = NULL;
            }
            if(instance->txrx_state != SubGhzTxRxStateIDLE) {
                subghz_txrx_idle(instance);
            }
            subghz_txrx_tx_block_take_back();
        }

    } while(false);
    furi_string_free(temp_str);
    return ret;
}

void subghz_txrx_rx_start(SubGhzTxRx* instance) {
    furi_assert(instance);
    subghz_txrx_stop(instance);
    // A send or a plugin that ended on a tight heap can leave the block untaken. Everything it used
    // is back by now, so this is the moment to try again rather than go without it all session
    subghz_txrx_tx_block_take_back();
    uint8_t* preset_data = subghz_setting_get_preset_data_by_name(
        subghz_txrx_get_setting(instance), furi_string_get_cstr(instance->preset->name));
    if(preset_data == NULL) {
        FURI_LOG_E(
            TAG, "Unknown name preset \" %s \"", furi_string_get_cstr(instance->preset->name));
        return;
    }
    subghz_txrx_begin(instance, preset_data);
    subghz_txrx_rx(instance, instance->preset->frequency);
}

void subghz_txrx_set_need_save_callback(
    SubGhzTxRx* instance,
    SubGhzTxRxNeedSaveCallback callback,
    void* context) {
    furi_assert(instance);
    instance->need_save_callback = callback;
    instance->need_save_context = context;
}

static void subghz_txrx_tx_stop(SubGhzTxRx* instance) {
    furi_assert(instance);
    furi_assert(instance->txrx_state == SubGhzTxRxStateTx);
    //Stop TX
    subghz_devices_stop_async_tx(instance->radio_device);
    subghz_transmitter_stop(instance->transmitter);
    subghz_transmitter_free(instance->transmitter);
    instance->transmitter = NULL;
    subghz_txrx_tx_block_take_back();

    //if protocol dynamic then we save the last upload
    //but only when we transmitted our own fff_data (bound to file_path)
    //never for history/RX signals, which would overwrite an unrelated file
    if(instance->tx_from_internal_fff &&
       instance->decoder_result->protocol->type == SubGhzProtocolTypeDynamic) {
        if(instance->need_save_callback) {
            instance->need_save_callback(instance->need_save_context);
        }
    }
    subghz_txrx_idle(instance);
    subghz_txrx_speaker_off(instance);
}

FlipperFormat* subghz_txrx_get_fff_data(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->fff_data;
}

SubGhzSetting* subghz_txrx_get_setting(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->setting;
}

void subghz_txrx_stop(SubGhzTxRx* instance) {
    furi_assert(instance);

    switch(instance->txrx_state) {
    case SubGhzTxRxStateTx:
        subghz_txrx_tx_stop(instance);
        subghz_txrx_speaker_unmute(instance);
        break;
    case SubGhzTxRxStateRx:
        subghz_txrx_rx_end(instance);
        subghz_txrx_speaker_mute(instance);
        break;

    default:
        break;
    }
}

void subghz_txrx_hopper_update(SubGhzTxRx* instance, float stay_threshold) {
    furi_assert(instance);

    switch(instance->hopper_state) {
    case SubGhzHopperStateOFF:
    case SubGhzHopperStatePause:
        return;
    case SubGhzHopperStateRSSITimeOut:
        if(instance->hopper_timeout != 0) {
            instance->hopper_timeout--;
            return;
        }
        break;
    default:
        break;
    }
    //    Init value isn't using
    //    float rssi = -127.0f;
    if(instance->hopper_state != SubGhzHopperStateRSSITimeOut) {
        // See RSSI Calculation timings in CC1101 17.3 RSSI
        float rssi = subghz_devices_get_rssi(instance->radio_device);

        // Stay if RSSI is high enough
        if(rssi > stay_threshold) {
            instance->hopper_timeout = 10;
            instance->hopper_state = SubGhzHopperStateRSSITimeOut;
            return;
        }
    } else {
        instance->hopper_state = SubGhzHopperStateRunning;
    }
    // Select next frequency
    if(instance->hopper_idx_frequency <
       subghz_setting_get_hopper_frequency_count(instance->setting) - 1) {
        instance->hopper_idx_frequency++;
    } else {
        instance->hopper_idx_frequency = 0;
    }

    if(instance->txrx_state == SubGhzTxRxStateRx) {
        subghz_txrx_rx_end(instance);
    }
    if(instance->txrx_state == SubGhzTxRxStateIDLE) {
        //No radio check here: a hop is the hot path, and both callers of this run
        //subghz_txrx_radio_device_poll_active() earlier in the same tick, so a module
        //that went away is already caught without paying for it once per hop
        subghz_receiver_reset(instance->receiver);
        instance->preset->frequency =
            subghz_setting_get_hopper_frequency(instance->setting, instance->hopper_idx_frequency);
        subghz_txrx_rx(instance, instance->preset->frequency);
    }
}

SubGhzHopperState subghz_txrx_hopper_get_state(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->hopper_state;
}

void subghz_txrx_hopper_set_state(SubGhzTxRx* instance, SubGhzHopperState state) {
    furi_assert(instance);
    instance->hopper_state = state;
}

void subghz_txrx_hopper_unpause(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->hopper_state == SubGhzHopperStatePause) {
        instance->hopper_state = SubGhzHopperStateRunning;
    }
}

void subghz_txrx_hopper_pause(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->hopper_state == SubGhzHopperStateRunning) {
        instance->hopper_state = SubGhzHopperStatePause;
    }
}

void subghz_txrx_speaker_on(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->debug_pin_state) {
        subghz_devices_set_async_mirror_pin(instance->radio_device, &gpio_ibutton);
    }

    if(instance->speaker_state == SubGhzSpeakerStateEnable) {
        if(furi_hal_speaker_acquire(30)) {
            if(!instance->debug_pin_state) {
                subghz_devices_set_async_mirror_pin(instance->radio_device, &gpio_speaker);
            }
        }
    }
}

void subghz_txrx_speaker_off(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->debug_pin_state) {
        subghz_devices_set_async_mirror_pin(instance->radio_device, NULL);
    }
    if(instance->speaker_state != SubGhzSpeakerStateDisable) {
        if(furi_hal_speaker_is_mine()) {
            if(!instance->debug_pin_state) {
                subghz_devices_set_async_mirror_pin(instance->radio_device, NULL);
            }
            furi_hal_speaker_release();
            if(instance->speaker_state == SubGhzSpeakerStateShutdown)
                instance->speaker_state = SubGhzSpeakerStateDisable;
        }
    }
}

void subghz_txrx_speaker_mute(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->debug_pin_state) {
        subghz_devices_set_async_mirror_pin(instance->radio_device, NULL);
    }
    if(instance->speaker_state == SubGhzSpeakerStateEnable) {
        if(furi_hal_speaker_is_mine()) {
            if(!instance->debug_pin_state) {
                subghz_devices_set_async_mirror_pin(instance->radio_device, NULL);
            }
        }
    }
}

void subghz_txrx_speaker_unmute(SubGhzTxRx* instance) {
    furi_assert(instance);
    if(instance->debug_pin_state) {
        subghz_devices_set_async_mirror_pin(instance->radio_device, &gpio_ibutton);
    }
    if(instance->speaker_state == SubGhzSpeakerStateEnable) {
        if(furi_hal_speaker_is_mine()) {
            if(!instance->debug_pin_state) {
                subghz_devices_set_async_mirror_pin(instance->radio_device, &gpio_speaker);
            }
        }
    }
}

void subghz_txrx_speaker_set_state(SubGhzTxRx* instance, SubGhzSpeakerState state) {
    furi_assert(instance);
    instance->speaker_state = state;
}

SubGhzSpeakerState subghz_txrx_speaker_get_state(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->speaker_state;
}

bool subghz_txrx_load_decoder_by_name_protocol(SubGhzTxRx* instance, const char* name_protocol) {
    furi_assert(instance);
    furi_assert(name_protocol);
    bool res = false;
    instance->decoder_result =
        subghz_receiver_search_decoder_base_by_name(instance->receiver, name_protocol);
    if(instance->decoder_result) {
        res = true;
    }
    return res;
}

SubGhzProtocolDecoderBase* subghz_txrx_get_decoder(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->decoder_result;
}

bool subghz_txrx_protocol_is_serializable(SubGhzTxRx* instance) {
    furi_assert(instance);
    return (instance->decoder_result->protocol->flag & SubGhzProtocolFlag_Save) ==
           SubGhzProtocolFlag_Save;
}

bool subghz_txrx_protocol_is_transmittable(SubGhzTxRx* instance, bool check_type) {
    furi_assert(instance);
    const SubGhzProtocol* protocol = instance->decoder_result->protocol;
    if(check_type) {
        return ((protocol->flag & SubGhzProtocolFlag_Send) == SubGhzProtocolFlag_Send) &&
               protocol->encoder->deserialize && protocol->type == SubGhzProtocolTypeStatic;
    }
    return ((protocol->flag & SubGhzProtocolFlag_Send) == SubGhzProtocolFlag_Send) &&
           protocol->encoder->deserialize;
}

void subghz_txrx_receiver_set_filter(SubGhzTxRx* instance, SubGhzProtocolFlag filter) {
    furi_assert(instance);
    subghz_receiver_set_filter(instance->receiver, filter);
}

void subghz_txrx_set_rx_callback(
    SubGhzTxRx* instance,
    SubGhzReceiverCallback callback,
    void* context) {
    subghz_receiver_set_rx_callback(instance->receiver, callback, context);
}

void subghz_txrx_set_raw_file_encoder_worker_callback_end(
    SubGhzTxRx* instance,
    SubGhzProtocolEncoderRAWCallbackEnd callback,
    void* context) {
    subghz_protocol_raw_file_encoder_worker_set_callback_end(
        (SubGhzProtocolEncoderRAW*)subghz_transmitter_get_protocol_instance(instance->transmitter),
        callback,
        context);
}

bool subghz_txrx_radio_device_is_external_connected(SubGhzTxRx* instance, const char* name) {
    furi_assert(instance);

    bool is_connect = false;
    bool is_otg_enabled = furi_hal_power_is_otg_enabled();

    if(!is_otg_enabled) {
        subghz_txrx_radio_device_power_on(instance);
    }

    const SubGhzDevice* device = subghz_devices_get_by_name(name);
    if(device) {
        is_connect = subghz_devices_is_connect(device);
    }

    if(!is_otg_enabled) {
        subghz_txrx_radio_device_power_off(instance);
    }
    return is_connect;
}

SubGhzRadioDeviceType
    subghz_txrx_radio_device_set(SubGhzTxRx* instance, SubGhzRadioDeviceType radio_device_type) {
    furi_assert(instance);

    //what was asked for, which outlives a module that stops answering
    instance->radio_device_external_wanted =
        (radio_device_type == SubGhzRadioDeviceTypeExternalCC1101);

    //Tear the external module down first: begin() is what actually self-tests it,
    //so re-running that is how a module that came or went gets noticed
    if(instance->radio_device_type != SubGhzRadioDeviceTypeInternal) {
        subghz_devices_end(instance->radio_device);
    }

    if(radio_device_type == SubGhzRadioDeviceTypeExternalCC1101) {
        subghz_txrx_radio_device_power_on(instance);
        const SubGhzDevice* device = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_EXT_NAME);
        if(device == NULL) {
            //a missing driver and missing hardware are very different problems
            FURI_LOG_E(TAG, "No %s driver loaded", SUBGHZ_DEVICE_CC1101_EXT_NAME);
        } else if(subghz_devices_begin(device)) {
            instance->radio_device = device;
            instance->radio_device_type = SubGhzRadioDeviceTypeExternalCC1101;
            return instance->radio_device_type;
        } else {
            //begin() allocates before it self-tests, so a failure still has to be freed
            subghz_devices_end(device);
            FURI_LOG_W(TAG, "External radio did not answer, using internal");
        }
    }

    subghz_txrx_radio_device_power_off(instance);
    instance->radio_device = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
    instance->radio_device_type = SubGhzRadioDeviceTypeInternal;

    return instance->radio_device_type;
}

SubGhzRadioDeviceType subghz_txrx_radio_device_get(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->radio_device_type;
}

float subghz_txrx_radio_device_get_rssi(SubGhzTxRx* instance) {
    furi_assert(instance);
    return subghz_devices_get_rssi(instance->radio_device);
}

const char* subghz_txrx_radio_device_get_name(SubGhzTxRx* instance) {
    furi_assert(instance);
    return subghz_devices_get_name(instance->radio_device);
}

bool subghz_txrx_radio_device_is_frequency_valid(SubGhzTxRx* instance, uint32_t frequency) {
    furi_assert(instance);
    return subghz_devices_is_frequency_valid(instance->radio_device, frequency);
}

void subghz_txrx_set_debug_pin_state(SubGhzTxRx* instance, bool state) {
    furi_assert(instance);
    instance->debug_pin_state = state;
}

bool subghz_txrx_get_debug_pin_state(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->debug_pin_state;
}

void subghz_txrx_reset_dynamic_and_custom_btns(SubGhzTxRx* instance) {
    furi_assert(instance);
    subghz_environment_reset_keeloq(instance->environment);

    faac_slh_reset_prog_mode();

    subghz_custom_btns_reset();

    // A scene left with the button held gets no release, and the flag outlives the app
    subghz_block_generic_global.endless_tx = false;
}

SubGhzReceiver* subghz_txrx_get_receiver(SubGhzTxRx* instance) {
    furi_assert(instance);
    return instance->receiver;
}

//Every sample reaches the decoders through here so that the app can keep its
//own clock of how much air has been decoded. The sample is fed first and
//counted afterwards: a decoder reports a frame from inside
//subghz_receiver_decode(), and the duration being fed at that moment is the gap
//that terminated the frame, so during the callback the clock reads the end of
//the frame's data rather than the end of the silence that followed it
void subghz_txrx_decode(SubGhzTxRx* instance, bool level, uint32_t duration) {
    furi_assert(instance);
    subghz_receiver_decode(instance->receiver, level, duration);
    instance->air_time_us += duration;
}

uint32_t subghz_txrx_get_air_time_ms(SubGhzTxRx* instance) {
    furi_assert(instance);
    return (uint32_t)(instance->air_time_us / 1000);
}

void subghz_txrx_set_default_preset(SubGhzTxRx* instance, uint32_t frequency) {
    furi_assert(instance);

    const char* default_modulation = "AM650";
    if(frequency == 0) {
        frequency = subghz_setting_get_default_frequency(subghz_txrx_get_setting(instance));
    }
    subghz_txrx_set_preset(instance, default_modulation, frequency, NULL, 0);
}

const char* subghz_txrx_set_preset_internal(
    SubGhzTxRx* instance,
    uint32_t frequency,
    uint8_t index,
    uint8_t tx_power) {
    furi_assert(instance);

    //Grab the prset name.
    SubGhzSetting* setting = subghz_txrx_get_setting(instance);
    const char* preset_name = subghz_setting_get_preset_name(setting, index);
    subghz_setting_set_default_frequency(setting, frequency);

    //Get the preset data now so we can set TX power.
    uint8_t* preset_data = subghz_setting_get_preset_data(setting, index);
    size_t preset_data_size = subghz_setting_get_preset_data_size(setting, index);

    //Edit TX power, if necessary.
    subghz_txrx_set_tx_power(preset_data, preset_data_size, tx_power);

    //Set the Updated Preset.
    subghz_txrx_set_preset(instance, preset_name, frequency, preset_data, preset_data_size);

    return preset_name;
}
