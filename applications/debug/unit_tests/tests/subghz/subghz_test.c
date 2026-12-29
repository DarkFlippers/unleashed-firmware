#include <furi.h>
#include <furi_hal.h>
#include "../test.h" // IWYU pragma: keep
#include <lib/subghz/receiver.h>
#include <lib/subghz/transmitter.h>
#include <lib/subghz/subghz_keystore.h>
#include <lib/subghz/subghz_keystore_i.h>
#include <lib/subghz/subghz_file_encoder_worker.h>
#include <lib/subghz/subghz_ignore_list_i.h>
#include <lib/subghz/blocks/custom_btn.h>
#include <lib/subghz/blocks/generic_i.h>
#include <lib/subghz/protocols/protocol_items.h>
#include <flipper_format/flipper_format_i.h>
#include <toolbox/stream/stream.h>
#include <lib/subghz/devices/devices.h>
#include <lib/subghz/devices/cc1101_int/cc1101_int_interconnect.h>
#include <lib/subghz/devices/cc1101_configs.h>
#include <applications/drivers/subghz/cc1101_ext/cc1101_ext_interconnect.h>

#define TAG "SubGhzTest"

#define KEYSTORE_DIR_NAME       EXT_PATH("subghz/assets/keeloq_mfcodes")
#define CAME_ATOMO_DIR_NAME     EXT_PATH("subghz/assets/came_atomo")
#define NICE_FLOR_S_DIR_NAME    EXT_PATH("subghz/assets/nice_flor_s")
#define ALUTECH_AT_4N_DIR_NAME  EXT_PATH("subghz/assets/alutech_at_4n")
#define TEST_RANDOM_DIR_NAME    EXT_PATH("unit_tests/subghz/test_random_raw.sub")
#define TEST_RANDOM_COUNT_PARSE 339
#define TEST_TIMEOUT            10000

static SubGhzEnvironment* environment_handler;
static SubGhzReceiver* receiver_handler;
//static SubGhzTransmitter* transmitter_handler;
static SubGhzFileEncoderWorker* file_worker_encoder_handler;
static uint16_t subghz_test_decoder_count = 0;

static void subghz_test_rx_callback(
    SubGhzReceiver* receiver,
    SubGhzProtocolDecoderBase* decoder_base,
    void* context) {
    UNUSED(receiver);
    UNUSED(context);
    FuriString* text;
    text = furi_string_alloc();
    subghz_protocol_decoder_base_get_string(decoder_base, text);
    subghz_receiver_reset(receiver_handler);
    FURI_LOG_T(TAG, "\r\n%s", furi_string_get_cstr(text));
    furi_string_free(text);
    subghz_test_decoder_count++;
}

static void subghz_test_init(void) {
    environment_handler = subghz_environment_alloc();
    subghz_environment_set_nice_flor_s_rainbow_table_file_name(
        environment_handler, NICE_FLOR_S_DIR_NAME);
    subghz_environment_set_alutech_at_4n_rainbow_table_file_name(
        environment_handler, ALUTECH_AT_4N_DIR_NAME);
    subghz_environment_set_protocol_registry(
        environment_handler, (void*)&subghz_protocol_registry);

    subghz_devices_init();

    receiver_handler = subghz_receiver_alloc_init(environment_handler);
    subghz_receiver_set_filter(receiver_handler, SubGhzProtocolFlag_Decodable);
    subghz_receiver_set_rx_callback(receiver_handler, subghz_test_rx_callback, NULL);
}

static void subghz_test_deinit(void) {
    subghz_devices_deinit();
    subghz_receiver_free(receiver_handler);
    subghz_environment_free(environment_handler);
}

static bool subghz_decoder_test(const char* path, const char* name_decoder) {
    subghz_test_decoder_count = 0;
    subghz_receiver_reset(receiver_handler);
    uint32_t test_start = furi_get_tick();

    SubGhzProtocolDecoderBase* decoder =
        subghz_receiver_search_decoder_base_by_name(receiver_handler, name_decoder);
    if(!decoder) {
        printf("Test decoder %s: not among the receiver's decodable protocols\r\n", name_decoder);
    }

    if(decoder) {
        file_worker_encoder_handler = subghz_file_encoder_worker_alloc();
        if(subghz_file_encoder_worker_start(file_worker_encoder_handler, path, NULL)) {
            // the worker needs a file in order to open and read part of the file
            furi_delay_ms(100);

            while(furi_get_tick() - test_start < TEST_TIMEOUT) {
                LevelDuration level_duration =
                    subghz_file_encoder_worker_get_level_duration(file_worker_encoder_handler);
                // Let the worker refill: a wait means this loop drained its buffer first, and
                // leaves the duration field uninitialised. End of file arrives as a reset.
                furi_thread_yield();
                if(level_duration_is_wait(level_duration)) continue;
                if(level_duration_is_reset(level_duration)) break;

                bool level = level_duration_get_level(level_duration);
                uint32_t duration = level_duration_get_duration(level_duration);
                decoder->protocol->decoder->feed(decoder, level, duration);
            }
            furi_delay_ms(10);
        }
        if(subghz_file_encoder_worker_is_running(file_worker_encoder_handler)) {
            subghz_file_encoder_worker_stop(file_worker_encoder_handler);
        }
        subghz_file_encoder_worker_free(file_worker_encoder_handler);
    }
    FURI_LOG_T(TAG, "Decoder count parse %d", subghz_test_decoder_count);
    if(furi_get_tick() - test_start > TEST_TIMEOUT) {
        printf("Test decoder %s ERROR TimeOut\r\n", name_decoder);
        return false;
    }
    if(subghz_test_decoder_count == 0) {
        printf("Test decoder %s decoded nothing\r\n", name_decoder);
        return false;
    }
    return true;
}

static bool subghz_decode_random_test(const char* path) {
    subghz_test_decoder_count = 0;
    subghz_receiver_reset(receiver_handler);
    uint32_t test_start = furi_get_tick();

    file_worker_encoder_handler = subghz_file_encoder_worker_alloc();
    if(subghz_file_encoder_worker_start(file_worker_encoder_handler, path, NULL)) {
        // the worker needs a file in order to open and read part of the file
        furi_delay_ms(100);

        while(furi_get_tick() - test_start < TEST_TIMEOUT * 10) {
            LevelDuration level_duration =
                subghz_file_encoder_worker_get_level_duration(file_worker_encoder_handler);
            // Let the worker refill: a wait leaves its duration field uninitialised, and feeding
            // that garbage would move this count, which is the whole result of this test
            furi_thread_yield();
            if(level_duration_is_wait(level_duration)) continue;
            if(level_duration_is_reset(level_duration)) break;

            bool level = level_duration_get_level(level_duration);
            uint32_t duration = level_duration_get_duration(level_duration);
            subghz_receiver_decode(receiver_handler, level, duration);
        }
        furi_delay_ms(10);
        if(subghz_file_encoder_worker_is_running(file_worker_encoder_handler)) {
            subghz_file_encoder_worker_stop(file_worker_encoder_handler);
        }
        subghz_file_encoder_worker_free(file_worker_encoder_handler);
    }
    FURI_LOG_D(TAG, "Decoder count parse %d", subghz_test_decoder_count);
    if(furi_get_tick() - test_start > TEST_TIMEOUT * 10) {
        printf("Random test ERROR TimeOut\r\n");
        return false;
    }
    if(subghz_test_decoder_count == TEST_RANDOM_COUNT_PARSE) {
        return true;
    }
    // On stdout like the other failures here: the FURI_LOG_D above is off at the default log
    // level anyway, and TEST_RANDOM_COUNT_PARSE cannot be retuned without seeing this number
    printf(
        "Random test decoded %d signals, expected %d\r\n",
        subghz_test_decoder_count,
        TEST_RANDOM_COUNT_PARSE);
    return false;
}

static bool subghz_encoder_test(const char* path) {
    subghz_test_decoder_count = 0;
    subghz_receiver_reset(receiver_handler);
    uint32_t test_start = furi_get_tick();
    FuriString* temp_str;
    temp_str = furi_string_alloc();
    bool file_load = false;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FlipperFormat* fff_data_file = flipper_format_file_alloc(storage);

    do {
        if(!flipper_format_file_open_existing(fff_data_file, path)) {
            FURI_LOG_E(TAG, "Error open file %s", path);
            break;
        }

        if(!flipper_format_read_string(fff_data_file, "Preset", temp_str)) {
            FURI_LOG_E(TAG, "Missing Preset");
            break;
        }

        if(!flipper_format_read_string(fff_data_file, "Protocol", temp_str)) {
            FURI_LOG_E(TAG, "Missing Protocol");
            break;
        }
        file_load = true;
    } while(false);
    SubGhzTransmitter* transmitter = NULL;
    if(file_load) {
        transmitter =
            subghz_transmitter_alloc_init(environment_handler, furi_string_get_cstr(temp_str));
        if(!transmitter) {
            // Guarded, not asserted: the deserialize below furi_checks it, which would take the
            // rest of the suite down with this one test
            printf(
                "Test encoder %s: no encoder for this protocol\r\n",
                furi_string_get_cstr(temp_str));
        }
    }
    if(transmitter) {
        subghz_custom_btns_reset();
        SubGhzProtocolStatus status = subghz_transmitter_deserialize(transmitter, fff_data_file);
        if(status != SubGhzProtocolStatusOk) {
            // Leaves is_running false, so the transmitter yields nothing and the round trip
            // fails without saying that the fixture, not the encoder, is what broke
            printf(
                "Test encoder %s: deserialize failed, status %d\r\n",
                furi_string_get_cstr(temp_str),
                status);
        }

        SubGhzProtocolDecoderBase* decoder = subghz_receiver_search_decoder_base_by_name(
            receiver_handler, furi_string_get_cstr(temp_str));
        if(!decoder) {
            printf(
                "Test encoder %s: not among the receiver's decodable protocols\r\n",
                furi_string_get_cstr(temp_str));
        }

        if(decoder) {
            // Mirror furi_hal_subghz_async_tx_middleware_get_duration(): same-level durations
            // reach the radio merged. Legrand's sync low runs straight into the leading low of
            // its first key bit, and dooya and revers_rb2 end a frame on the low that the next
            // repeat's first low continues - none of the three sync without the merge.
            // Its dropping of a leading and a trailing low is not mirrored: the carrier is off
            // either side of a burst anyway, so a receiver sees both.
            bool pending_level = false;
            uint32_t pending_duration = 0;
            while(furi_get_tick() - test_start < TEST_TIMEOUT) {
                LevelDuration level_duration = subghz_transmitter_yield(transmitter);
                if(level_duration_is_reset(level_duration)) {
                    break;
                }

                bool level = level_duration_get_level(level_duration);
                if((pending_duration != 0) && (level != pending_level)) {
                    decoder->protocol->decoder->feed(decoder, pending_level, pending_duration);
                    pending_duration = 0;
                }
                pending_level = level;
                pending_duration += level_duration_get_duration(level_duration);
            }

            if(pending_duration != 0) {
                decoder->protocol->decoder->feed(decoder, pending_level, pending_duration);
            }
            furi_delay_ms(10);
        }
    }
    if(transmitter) {
        subghz_transmitter_free(transmitter);
    }
    flipper_format_free(fff_data_file);
    FURI_LOG_T(TAG, "Decoder count parse %d", subghz_test_decoder_count);
    if(furi_get_tick() - test_start > TEST_TIMEOUT) {
        printf("Test encoder %s ERROR TimeOut\r\n", furi_string_get_cstr(temp_str));
        subghz_test_decoder_count = 0;
    } else if(subghz_test_decoder_count == 0) {
        printf(
            "Test encoder %s: its own decoder read nothing back\r\n",
            furi_string_get_cstr(temp_str));
    }
    furi_string_free(temp_str);

    return subghz_test_decoder_count ? true : false;
}

MU_TEST(subghz_keystore_test) {
    mu_assert(
        subghz_environment_load_keystore(environment_handler, KEYSTORE_DIR_NAME),
        "Test keystore error");
}

typedef enum {
    SubGhzHalAsyncTxTestTypeNormal,
    SubGhzHalAsyncTxTestTypeInvalidStart,
    SubGhzHalAsyncTxTestTypeInvalidMid,
    SubGhzHalAsyncTxTestTypeInvalidEnd,
    SubGhzHalAsyncTxTestTypeResetStart,
    SubGhzHalAsyncTxTestTypeResetMid,
    SubGhzHalAsyncTxTestTypeResetEnd,
} SubGhzHalAsyncTxTestType;

typedef struct {
    SubGhzHalAsyncTxTestType type;
    size_t pos;
} SubGhzHalAsyncTxTest;

#define SUBGHZ_HAL_TEST_DURATION 3

static LevelDuration subghz_hal_async_tx_test_yield(void* context) {
    SubGhzHalAsyncTxTest* test = context;
    bool is_odd = test->pos % 2;

    if(test->type == SubGhzHalAsyncTxTestTypeNormal) {
        if(test->pos < FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_make(is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else if(test->type == SubGhzHalAsyncTxTestTypeInvalidStart) {
        if(test->pos == 0) {
            test->pos++;
            return level_duration_make(!is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos < FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_make(is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else if(test->type == SubGhzHalAsyncTxTestTypeInvalidMid) {
        if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_HALF / 2) {
            test->pos++;
            return level_duration_make(!is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos < FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_make(is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else if(test->type == SubGhzHalAsyncTxTestTypeInvalidEnd) {
        if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL - 1) {
            test->pos++;
            return level_duration_make(!is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos < FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_make(is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * 8) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else if(test->type == SubGhzHalAsyncTxTestTypeResetStart) {
        if(test->pos == 0) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else if(test->type == SubGhzHalAsyncTxTestTypeResetMid) {
        if(test->pos < FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_HALF / 2) {
            test->pos++;
            return level_duration_make(is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_HALF / 2) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else if(test->type == SubGhzHalAsyncTxTestTypeResetEnd) {
        if(test->pos < FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL) {
            test->pos++;
            return level_duration_make(is_odd, SUBGHZ_HAL_TEST_DURATION);
        } else if(test->pos == FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL) {
            test->pos++;
            return level_duration_reset();
        } else {
            furi_crash("Yield after reset");
        }
    } else {
        furi_crash();
    }
}

bool subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestType type) {
    SubGhzHalAsyncTxTest test = {0};
    test.type = type;
    furi_hal_subghz_reset();
    furi_hal_subghz_load_custom_preset(subghz_device_cc1101_preset_ook_650khz_async_regs);
    furi_hal_subghz_set_frequency_and_path(433920000);

    if(!furi_hal_subghz_start_async_tx(subghz_hal_async_tx_test_yield, &test)) {
        mu_warn("SubGHZ transmission is prohibited");
        return false;
    }

    FuriHalCortexTimer timer = furi_hal_cortex_timer_get(30000000);

    while(!furi_hal_subghz_is_async_tx_complete()) {
        if(furi_hal_cortex_timer_is_expired(timer)) {
            furi_hal_subghz_stop_async_tx();
            furi_hal_subghz_sleep();
            return false;
        }
        furi_delay_ms(10);
    }
    furi_hal_subghz_stop_async_tx();
    furi_hal_subghz_sleep();

    return true;
}

MU_TEST(subghz_hal_async_tx_test) {
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeNormal),
        "Test furi_hal_async_tx normal");
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeInvalidStart),
        "Test furi_hal_async_tx invalid start");
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeInvalidMid),
        "Test furi_hal_async_tx invalid mid");
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeInvalidEnd),
        "Test furi_hal_async_tx invalid end");
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeResetStart),
        "Test furi_hal_async_tx reset start");
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeResetMid),
        "Test furi_hal_async_tx reset mid");
    mu_assert(
        subghz_hal_async_tx_test_run(SubGhzHalAsyncTxTestTypeResetEnd),
        "Test furi_hal_async_tx reset end");
}

// Pins the .sub byte order of 64-bit fields: every saved file depends on it
MU_TEST(subghz_generic_hex_u64_test) {
    const uint64_t key = 0x0123456789ABCDEFULL;
    const uint8_t key_bytes[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    SubGhzRadioPreset preset = {.name = furi_string_alloc_set("AM650"), .frequency = 433920000};
    SubGhzBlockGeneric generic = {.protocol_name = "Princeton", .data = key, .data_count_bit = 24};
    FlipperFormat* ff = flipper_format_string_alloc();

    mu_assert_int_eq(
        SubGhzProtocolStatusOk, subghz_block_generic_serialize(&generic, ff, &preset));
    uint8_t written[sizeof(key_bytes)] = {0};
    mu_assert(flipper_format_rewind(ff), "Rewind failed");
    mu_assert(flipper_format_read_hex(ff, "Key", written, sizeof(written)), "Key missing");
    mu_assert_mem_eq(key_bytes, written, sizeof(key_bytes));

    SubGhzBlockGeneric loaded = {0};
    mu_assert_int_eq(SubGhzProtocolStatusOk, subghz_block_generic_deserialize(&loaded, ff));
    mu_assert(loaded.data == key, "Key read back differs");

    const uint64_t other = 0xFEDCBA9876543210ULL;
    const uint8_t other_bytes[] = {0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10};
    mu_assert(flipper_format_rewind(ff), "Rewind failed");
    mu_assert(subghz_block_generic_update_hex_u64(ff, "Key", other), "Update failed");
    mu_assert(flipper_format_rewind(ff), "Rewind failed");
    mu_assert(flipper_format_read_hex(ff, "Key", written, sizeof(written)), "Key missing");
    mu_assert_mem_eq(other_bytes, written, sizeof(other_bytes));

    mu_assert(flipper_format_rewind(ff), "Rewind failed");
    mu_assert(subghz_block_generic_insert_or_update_hex_u64(ff, "Data", key), "Insert failed");
    mu_assert(flipper_format_rewind(ff), "Rewind failed");
    mu_assert(flipper_format_read_hex(ff, "Data", written, sizeof(written)), "Data missing");
    mu_assert_mem_eq(key_bytes, written, sizeof(key_bytes));

    uint64_t value = other;
    mu_assert(flipper_format_rewind(ff), "Rewind failed");
    mu_assert(!subghz_block_generic_read_hex_u64(ff, "Missing", &value), "Missing key read");
    mu_assert(value == other, "Failed read changed the value");

    flipper_format_free(ff);
    furi_string_free(preset.name);
}

//test decoders
MU_TEST(subghz_decoder_came_atomo_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/came_atomo_raw.sub"), SUBGHZ_PROTOCOL_CAME_ATOMO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_CAME_ATOMO_NAME " error\r\n");
}

MU_TEST(subghz_decoder_came_test) {
    mu_assert(
        subghz_decoder_test(EXT_PATH("unit_tests/subghz/came_raw.sub"), SUBGHZ_PROTOCOL_CAME_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_CAME_NAME " error\r\n");
}

MU_TEST(subghz_decoder_proteco_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/proteco_raw.sub"), SUBGHZ_PROTOCOL_PROTECO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_PROTECO_NAME " error\r\n");
}

MU_TEST(subghz_decoder_proteco_b_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/proteco_b_raw.sub"), SUBGHZ_PROTOCOL_PROTECO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_PROTECO_NAME " B error\r\n");
}

MU_TEST(subghz_decoder_proteco_c_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/proteco_c_raw.sub"), SUBGHZ_PROTOCOL_PROTECO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_PROTECO_NAME " C error\r\n");
}

MU_TEST(subghz_decoder_came_twee_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/came_twee_raw.sub"), SUBGHZ_PROTOCOL_CAME_TWEE_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_CAME_TWEE_NAME " error\r\n");
}

MU_TEST(subghz_decoder_faac_slh_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/faac_slh_raw.sub"), SUBGHZ_PROTOCOL_FAAC_SLH_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_FAAC_SLH_NAME " error\r\n");
}

MU_TEST(subghz_decoder_gate_tx_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/gate_tx_raw.sub"), SUBGHZ_PROTOCOL_GATE_TX_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_GATE_TX_NAME " error\r\n");
}

MU_TEST(subghz_decoder_hormann_hsm_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/hormann_hsm_raw.sub"), SUBGHZ_PROTOCOL_HORMANN_HSM_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_HORMANN_HSM_NAME " error\r\n");
}

MU_TEST(subghz_decoder_ido_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/ido_117_111_raw.sub"), SUBGHZ_PROTOCOL_IDO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_IDO_NAME " error\r\n");
}

MU_TEST(subghz_decoder_keeloq_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/doorhan_raw.sub"), SUBGHZ_PROTOCOL_KEELOQ_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_KEELOQ_NAME " error\r\n");
}

MU_TEST(subghz_decoder_nero_radio_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/nero_radio_raw.sub"), SUBGHZ_PROTOCOL_NERO_RADIO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_NERO_RADIO_NAME " error\r\n");
}

MU_TEST(subghz_decoder_nero_sketch_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/nero_sketch_raw.sub"), SUBGHZ_PROTOCOL_NERO_SKETCH_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_NERO_SKETCH_NAME " error\r\n");
}

MU_TEST(subghz_decoder_nice_flo_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/nice_flo_raw.sub"), SUBGHZ_PROTOCOL_NICE_FLO_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_NICE_FLO_NAME " error\r\n");
}

MU_TEST(subghz_decoder_nice_flor_s_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/nice_flor_s_raw.sub"), SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME " error\r\n");
}

MU_TEST(subghz_decoder_princeton_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/Princeton_raw.sub"), SUBGHZ_PROTOCOL_PRINCETON_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_PRINCETON_NAME " error\r\n");
}

MU_TEST(subghz_decoder_somfy_keytis_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/Somfy_keytis_raw.sub"), SUBGHZ_PROTOCOL_SOMFY_KEYTIS_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_SOMFY_KEYTIS_NAME " error\r\n");
}

MU_TEST(subghz_decoder_somfy_telis_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/somfy_telis_raw.sub"), SUBGHZ_PROTOCOL_SOMFY_TELIS_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_SOMFY_TELIS_NAME " error\r\n");
}

MU_TEST(subghz_decoder_linear_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/linear_raw.sub"), SUBGHZ_PROTOCOL_LINEAR_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_LINEAR_NAME " error\r\n");
}

MU_TEST(subghz_decoder_linear_delta3_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/linear_delta3_raw.sub"),
            SUBGHZ_PROTOCOL_LINEAR_DELTA3_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_LINEAR_DELTA3_NAME " error\r\n");
}

MU_TEST(subghz_decoder_megacode_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/megacode_raw.sub"), SUBGHZ_PROTOCOL_MEGACODE_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_MEGACODE_NAME " error\r\n");
}

MU_TEST(subghz_decoder_secplus_v1_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/security_pls_1_0_raw.sub"),
            SUBGHZ_PROTOCOL_SECPLUS_V1_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_SECPLUS_V1_NAME " error\r\n");
}

MU_TEST(subghz_decoder_secplus_v2_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/security_pls_2_0_raw.sub"),
            SUBGHZ_PROTOCOL_SECPLUS_V2_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_SECPLUS_V2_NAME " error\r\n");
}

MU_TEST(subghz_decoder_holtek_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/holtek_raw.sub"), SUBGHZ_PROTOCOL_HOLTEK_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_HOLTEK_NAME " error\r\n");
}

MU_TEST(subghz_decoder_power_smart_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/power_smart_raw.sub"), SUBGHZ_PROTOCOL_POWER_SMART_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_POWER_SMART_NAME " error\r\n");
}

MU_TEST(subghz_decoder_marantec_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/marantec_raw.sub"), SUBGHZ_PROTOCOL_MARANTEC_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_MARANTEC_NAME " error\r\n");
}

MU_TEST(subghz_decoder_bett_test) {
    mu_assert(
        subghz_decoder_test(EXT_PATH("unit_tests/subghz/bett_raw.sub"), SUBGHZ_PROTOCOL_BETT_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_BETT_NAME " error\r\n");
}

MU_TEST(subghz_decoder_doitrand_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/doitrand_raw.sub"), SUBGHZ_PROTOCOL_DOITRAND_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_DOITRAND_NAME " error\r\n");
}

MU_TEST(subghz_decoder_phoenix_v2_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/phoenix_v2_raw.sub"), SUBGHZ_PROTOCOL_PHOENIX_V2_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_PHOENIX_V2_NAME " error\r\n");
}

MU_TEST(subghz_decoder_honeywell_wdb_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/honeywell_wdb_raw.sub"),
            SUBGHZ_PROTOCOL_HONEYWELL_WDB_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_HONEYWELL_WDB_NAME " error\r\n");
}

MU_TEST(subghz_decoder_magellan_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/magellan_raw.sub"), SUBGHZ_PROTOCOL_MAGELLAN_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_MAGELLAN_NAME " error\r\n");
}

MU_TEST(subghz_decoder_intertechno_v3_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/intertechno_v3_raw.sub"),
            SUBGHZ_PROTOCOL_INTERTECHNO_V3_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_INTERTECHNO_V3_NAME " error\r\n");
}

MU_TEST(subghz_decoder_clemsa_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/clemsa_raw.sub"), SUBGHZ_PROTOCOL_CLEMSA_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_CLEMSA_NAME " error\r\n");
}

MU_TEST(subghz_decoder_ansonic_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/ansonic_raw.sub"), SUBGHZ_PROTOCOL_ANSONIC_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_ANSONIC_NAME " error\r\n");
}

MU_TEST(subghz_decoder_smc5326_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/smc5326_raw.sub"), SUBGHZ_PROTOCOL_SMC5326_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_SMC5326_NAME " error\r\n");
}

MU_TEST(subghz_decoder_holtek_ht12x_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/holtek_ht12x_raw.sub"), SUBGHZ_PROTOCOL_HOLTEK_HT12X_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_HOLTEK_HT12X_NAME " error\r\n");
}

MU_TEST(subghz_decoder_dooya_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/dooya_raw.sub"), SUBGHZ_PROTOCOL_DOOYA_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_DOOYA_NAME " error\r\n");
}

MU_TEST(subghz_decoder_aok_test) {
    mu_assert(
        subghz_decoder_test(EXT_PATH("unit_tests/subghz/aok_raw.sub"), SUBGHZ_PROTOCOL_AOK_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_AOK_NAME " error\r\n");
}

MU_TEST(subghz_decoder_alutech_at_4n_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/alutech_at_4n_raw.sub"),
            SUBGHZ_PROTOCOL_ALUTECH_AT_4N_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_ALUTECH_AT_4N_NAME " error\r\n");
}

MU_TEST(subghz_decoder_nice_one_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/nice_one_raw.sub"), SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME " error\r\n");
}

MU_TEST(subghz_decoder_kinggates_stylo4k_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/kinggates_stylo4k_raw.sub"),
            SUBGHZ_PROTOCOL_KINGGATES_STYLO_4K_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_KINGGATES_STYLO_4K_NAME " error\r\n");
}

MU_TEST(subghz_decoder_mastercode_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/mastercode_raw.sub"), SUBGHZ_PROTOCOL_MASTERCODE_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_MASTERCODE_NAME " error\r\n");
}

MU_TEST(subghz_decoder_dickert_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/dickert_raw.sub"), SUBGHZ_PROTOCOL_DICKERT_MAHS_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_DICKERT_MAHS_NAME " error\r\n");
}

MU_TEST(subghz_decoder_legrand_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/legrand_raw.sub"), SUBGHZ_PROTOCOL_LEGRAND_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_LEGRAND_NAME " error\r\n");
}

MU_TEST(subghz_decoder_marantec24_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/marantec24_raw.sub"), SUBGHZ_PROTOCOL_MARANTEC24_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_MARANTEC24_NAME " error\r\n");
}

MU_TEST(subghz_decoder_freezer_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/freezer_raw.sub"), SUBGHZ_PROTOCOL_FREEZER_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_FREEZER_NAME " error\r\n");
}

MU_TEST(subghz_decoder_roger_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/roger_raw.sub"), SUBGHZ_PROTOCOL_ROGER_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_ROGER_NAME " error\r\n");
}

/* NOTE: subghz_decoder_test only asserts the decoder fires on the capture
 * (>=1 frame); it does NOT verify the decoded value. For Telcoma Edge that
 * means it would not catch a polarity-complemented decode (0x00CF603F instead
 * of the validated 0xFF309FC0). TODO: strengthen to assert the recovered key
 * value, and add an encoder round-trip test, once the harness supports it. */
MU_TEST(subghz_decoder_telcoma_edge_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/telcoma_edge_raw.sub"), SUBGHZ_PROTOCOL_TELCOMA_EDGE_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_TELCOMA_EDGE_NAME " error\r\n");
}

/* Non-gate channel capture (33-bit on-wire frame, one-hot channel marker) —
 * exercises the channel-aware decode path that the gate (32-bit) test misses. */
MU_TEST(subghz_decoder_telcoma_edge_ch_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/telcoma_edge_ch_raw.sub"),
            SUBGHZ_PROTOCOL_TELCOMA_EDGE_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_TELCOMA_EDGE_NAME " (channel) error\r\n");
}

MU_TEST(subghz_decoder_feron_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/feron_raw.sub"), SUBGHZ_PROTOCOL_FERON_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_FERON_NAME " error\r\n");
}

MU_TEST(subghz_decoder_gangqi_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/gangqi_raw.sub"), SUBGHZ_PROTOCOL_GANGQI_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_GANGQI_NAME " error\r\n");
}

MU_TEST(subghz_decoder_hollarm_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/hollarm_raw.sub"), SUBGHZ_PROTOCOL_HOLLARM_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_HOLLARM_NAME " error\r\n");
}

MU_TEST(subghz_decoder_reversrb2_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/revers_rb2_raw.sub"), SUBGHZ_PROTOCOL_REVERSRB2_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_REVERSRB2_NAME " error\r\n");
}

MU_TEST(subghz_decoder_hay21_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/hay21_raw.sub"), SUBGHZ_PROTOCOL_HAY21_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_HAY21_NAME " error\r\n");
}

MU_TEST(subghz_decoder_elplast_test) {
    mu_assert(
        subghz_decoder_test(
            EXT_PATH("unit_tests/subghz/elplast_raw.sub"), SUBGHZ_PROTOCOL_ELPLAST_NAME),
        "Test decoder " SUBGHZ_PROTOCOL_ELPLAST_NAME " error\r\n");
}

//test encoders
MU_TEST(subghz_encoder_princeton_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/princeton.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_PRINCETON_NAME " error\r\n");
}

MU_TEST(subghz_encoder_came_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/came.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_CAME_NAME " error\r\n");
}

MU_TEST(subghz_encoder_proteco_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/proteco.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_PROTECO_NAME " error\r\n");
}

MU_TEST(subghz_encoder_proteco_edit_button_test) {
    const uint32_t bit_count = 24;
    uint64_t key = 0;

    FlipperFormat* flipper_format = flipper_format_string_alloc();
    flipper_format_write_uint32(flipper_format, "Bit", &bit_count, 1);
    subghz_block_generic_insert_or_update_hex_u64(flipper_format, "Key", 0xDF2396);

    SubGhzTransmitter* transmitter =
        subghz_transmitter_alloc_init(environment_handler, SUBGHZ_PROTOCOL_PROTECO_NAME);
    subghz_block_generic_global.btn_length_bit = 3;
    subghz_block_generic_global_button_override_set(2);
    SubGhzProtocolStatus status = subghz_transmitter_deserialize(transmitter, flipper_format);
    subghz_transmitter_free(transmitter);
    subghz_block_generic_global_reset(NULL);

    flipper_format_rewind(flipper_format);
    subghz_block_generic_read_hex_u64(flipper_format, "Key", &key);
    flipper_format_free(flipper_format);

    mu_assert(status == SubGhzProtocolStatusOk, "Proteco: edited signal not loaded\r\n");
    mu_assert(key == 0xDF2394, "Proteco: edited button not in the key\r\n");
}

MU_TEST(subghz_encoder_came_twee_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/came_twee.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_CAME_TWEE_NAME " error\r\n");
}

MU_TEST(subghz_encoder_gate_tx_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/gate_tx.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_GATE_TX_NAME " error\r\n");
}

MU_TEST(subghz_encoder_nice_flo_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/nice_flo.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_NICE_FLO_NAME " error\r\n");
}

MU_TEST(subghz_encoder_keeloq_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/doorhan.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_KEELOQ_NAME " error\r\n");
}

MU_TEST(subghz_encoder_linear_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/linear.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_LINEAR_NAME " error\r\n");
}

MU_TEST(subghz_encoder_linear_delta3_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/linear_delta3.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_LINEAR_DELTA3_NAME " error\r\n");
}

MU_TEST(subghz_encoder_megacode_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/megacode.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_MEGACODE_NAME " error\r\n");
}

MU_TEST(subghz_encoder_holtek_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/holtek.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_HOLTEK_NAME " error\r\n");
}

MU_TEST(subghz_encoder_secplus_v1_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/security_pls_1_0.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_SECPLUS_V1_NAME " error\r\n");
}

MU_TEST(subghz_encoder_secplus_v2_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/security_pls_2_0.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_SECPLUS_V2_NAME " error\r\n");
}

MU_TEST(subghz_encoder_power_smart_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/power_smart.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_POWER_SMART_NAME " error\r\n");
}

MU_TEST(subghz_encoder_marantec_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/marantec.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_MARANTEC_NAME " error\r\n");
}

MU_TEST(subghz_encoder_bett_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/bett.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_BETT_NAME " error\r\n");
}

MU_TEST(subghz_encoder_doitrand_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/doitrand.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_DOITRAND_NAME " error\r\n");
}

MU_TEST(subghz_encoder_phoenix_v2_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/phoenix_v2.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_PHOENIX_V2_NAME " error\r\n");
}

MU_TEST(subghz_encoder_honeywell_wdb_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/honeywell_wdb.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_HONEYWELL_WDB_NAME " error\r\n");
}

MU_TEST(subghz_encoder_magellan_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/magellan.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_MAGELLAN_NAME " error\r\n");
}

MU_TEST(subghz_encoder_intertechno_v3_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/intertechno_v3.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_INTERTECHNO_V3_NAME " error\r\n");
}

MU_TEST(subghz_encoder_clemsa_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/clemsa.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_CLEMSA_NAME " error\r\n");
}

MU_TEST(subghz_encoder_ansonic_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/ansonic.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_ANSONIC_NAME " error\r\n");
}

MU_TEST(subghz_encoder_smc5326_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/smc5326.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_SMC5326_NAME " error\r\n");
}

MU_TEST(subghz_encoder_holtek_ht12x_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/holtek_ht12x.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_HOLTEK_HT12X_NAME " error\r\n");
}

MU_TEST(subghz_encoder_dooya_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/dooya.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_DOOYA_NAME " error\r\n");
}

MU_TEST(subghz_encoder_aok_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/aok.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_AOK_NAME " error\r\n");
}

MU_TEST(subghz_encoder_mastercode_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/mastercode.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_MASTERCODE_NAME " error\r\n");
}

MU_TEST(subghz_encoder_dickert_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/dickert_mahs.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_DICKERT_MAHS_NAME " error\r\n");
}

MU_TEST(subghz_encoder_legrand_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/legrand.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_LEGRAND_NAME " error\r\n");
}

MU_TEST(subghz_encoder_feron_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/feron.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_FERON_NAME " error\r\n");
}

MU_TEST(subghz_encoder_gangqi_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/gangqi.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_GANGQI_NAME " error\r\n");
}

MU_TEST(subghz_encoder_hollarm_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/hollarm.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_HOLLARM_NAME " error\r\n");
}

MU_TEST(subghz_encoder_reversrb2_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/revers_rb2.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_REVERSRB2_NAME " error\r\n");
}

MU_TEST(subghz_encoder_roger_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/roger.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_ROGER_NAME " error\r\n");
}

MU_TEST(subghz_encoder_marantec24_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/marantec24.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_MARANTEC24_NAME " error\r\n");
}

MU_TEST(subghz_encoder_freezer_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/freezer.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_FREEZER_NAME " error\r\n");
}

static SubGhzProtocolStatus
    subghz_bin_raw_encoder_load(SubGhzTransmitter* transmitter, uint8_t byte, uint32_t bit_count) {
    size_t byte_count = (bit_count + 7) / 8;
    uint8_t* data = malloc(byte_count);
    memset(data, byte, byte_count);
    uint32_t te = 400;

    FlipperFormat* flipper_format = flipper_format_string_alloc();
    flipper_format_write_header_cstr(flipper_format, "Flipper SubGhz Key File", 1);
    flipper_format_write_string_cstr(flipper_format, "Protocol", SUBGHZ_PROTOCOL_BIN_RAW_NAME);
    flipper_format_write_uint32(flipper_format, "Bit", &bit_count, 1);
    flipper_format_write_uint32(flipper_format, "TE", &te, 1);
    flipper_format_write_uint32(flipper_format, "Bit_RAW", &bit_count, 1);
    flipper_format_write_hex(flipper_format, "Data_RAW", data, byte_count);
    flipper_format_rewind(flipper_format);

    SubGhzProtocolStatus status = subghz_transmitter_deserialize(transmitter, flipper_format);
    flipper_format_free(flipper_format);
    free(data);
    return status;
}

MU_TEST(subghz_encoder_bin_raw_upload_size_test) {
    SubGhzTransmitter* transmitter =
        subghz_transmitter_alloc_init(environment_handler, SUBGHZ_PROTOCOL_BIN_RAW_NAME);

    // Load a short signal first, then a longer one into the same transmitter
    SubGhzProtocolStatus short_status = subghz_bin_raw_encoder_load(transmitter, 0xF0, 16 * 8);
    SubGhzProtocolStatus long_status = subghz_bin_raw_encoder_load(transmitter, 0x55, 256 * 8);
    // 0xAA changes level at every bit: one upload entry per bit, the buffer holds 2560
    SubGhzProtocolStatus full_status = subghz_bin_raw_encoder_load(transmitter, 0xAA, 2560);
    SubGhzProtocolStatus overflow_status = subghz_bin_raw_encoder_load(transmitter, 0xAA, 2561);
    SubGhzProtocolStatus dense_status = subghz_bin_raw_encoder_load(transmitter, 0x5A, 512 * 8);

    subghz_transmitter_free(transmitter);

    mu_assert(short_status == SubGhzProtocolStatusOk, "BinRAW: short signal not loaded\r\n");
    mu_assert(
        long_status == SubGhzProtocolStatusOk,
        "BinRAW: longer signal not loaded after a short one\r\n");
    mu_assert(
        full_status == SubGhzProtocolStatusOk,
        "BinRAW: signal that fills the upload buffer not loaded\r\n");
    mu_assert(
        overflow_status != SubGhzProtocolStatusOk,
        "BinRAW: signal one entry larger than the upload buffer loaded\r\n");
    mu_assert(
        dense_status != SubGhzProtocolStatusOk,
        "BinRAW: signal larger than the upload buffer loaded\r\n");
}

MU_TEST(subghz_encoder_elplast_test) {
    mu_assert(
        subghz_encoder_test(EXT_PATH("unit_tests/subghz/elplast.sub")),
        "Test encoder " SUBGHZ_PROTOCOL_ELPLAST_NAME " error\r\n");
}

static FlipperFormat* subghz_keeloq_key_file_alloc(const char* manufacture) {
    FlipperFormat* flipper_format = flipper_format_string_alloc();
    Stream* stream = flipper_format_get_raw_stream(flipper_format);
    stream_write_cstring(
        stream,
        "Filetype: Flipper SubGhz Key File\n"
        "Version: 1\n"
        "Frequency: 433920000\n"
        "Preset: FuriHalSubGhzPresetOok650Async\n"
        "Protocol: " SUBGHZ_PROTOCOL_KEELOQ_NAME "\n"
        "Bit: 64\n"
        "Key: C0 00 00 01 12 34 56 78\n"
        "Manufacture: ");
    stream_write_cstring(stream, manufacture);
    stream_write_cstring(stream, "\n");
    flipper_format_rewind(flipper_format);
    return flipper_format;
}

MU_TEST(subghz_keeloq_manufacture_name_lifetime_test) {
    // The keystore belongs to the environment and must not keep a pointer into a freed instance
    SubGhzKeystore* keystore = subghz_environment_get_keystore(environment_handler);

    const SubGhzProtocol* keeloq = subghz_protocol_registry_get_by_name(
        &subghz_protocol_registry, SUBGHZ_PROTOCOL_KEELOQ_NAME);
    mu_assert(keeloq, "KeeLoq: protocol not found\r\n");
    FlipperFormat* flipper_format = subghz_keeloq_key_file_alloc("DoorHan");
    void* decoder = keeloq->decoder->alloc(environment_handler);
    bool decoder_ok = keeloq->decoder->deserialize(decoder, flipper_format) ==
                      SubGhzProtocolStatusOk;
    const char* decoder_name = keystore->mfname;
    bool decoder_name_ok = strcmp(decoder_name, "DoorHan") == 0;
    keeloq->decoder->free(decoder);
    bool decoder_name_released = keystore->mfname != decoder_name;
    flipper_format_free(flipper_format);

    mu_assert(decoder_ok, "KeeLoq: decoder deserialize error\r\n");
    mu_assert(decoder_name_ok, "KeeLoq: manufacture name not taken from the file\r\n");
    mu_assert(
        decoder_name_released,
        "KeeLoq: keystore keeps the manufacture name of a freed decoder\r\n");

    // The encoder keeps the name from the file only for "Unknown"
    flipper_format = subghz_keeloq_key_file_alloc("Unknown");
    SubGhzTransmitter* transmitter =
        subghz_transmitter_alloc_init(environment_handler, SUBGHZ_PROTOCOL_KEELOQ_NAME);
    bool encoder_ok = subghz_transmitter_deserialize(transmitter, flipper_format) ==
                      SubGhzProtocolStatusOk;
    const char* encoder_name = keystore->mfname;
    bool encoder_name_ok = strcmp(encoder_name, "Unknown") == 0;
    subghz_transmitter_free(transmitter);
    bool encoder_name_released = keystore->mfname != encoder_name;
    flipper_format_free(flipper_format);

    mu_assert(encoder_ok, "KeeLoq: encoder deserialize error\r\n");
    mu_assert(encoder_name_ok, "KeeLoq: manufacture name not taken from the file\r\n");
    mu_assert(
        encoder_name_released,
        "KeeLoq: keystore keeps the manufacture name of a freed transmitter\r\n");
}

MU_TEST(subghz_random_test) {
    mu_assert(subghz_decode_random_test(TEST_RANDOM_DIR_NAME), "Random test error\r\n");
}

MU_TEST(subghz_device_registry_test) {
    // subghz_test_init() ran the registry scan, which picks drivers out of a shared folder by
    // file name - a driver that stops matching disappears with no other symptom.
    mu_assert(
        subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_EXT_NAME) != NULL,
        "No " SUBGHZ_DEVICE_CC1101_EXT_NAME " device: is radio_device_cc1101_ext.fal on the "
        "card, in apps_data/subghz/plugins?\r\n");
}

MU_TEST(subghz_device_begin_internal_test) {
    // The internal radio has no begin() of its own. Starting it must still succeed, or the
    // CLI `subghz rx`, `tx` and `tx_from_file` stop at "Device 0 failed to start"
    const SubGhzDevice* device = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
    mu_assert(device, "Internal radio device is not registered");
    mu_assert(subghz_devices_begin(device), "Internal radio begin() failed");
}

static bool subghz_ignore_list_test_has(const SubGhzIgnoreList* list, const char* name) {
    return subghz_ignore_list_get(
        list, subghz_protocol_registry_get_by_name(&subghz_protocol_registry, name));
}

// NULL if the file cannot be written
static SubGhzIgnoreList* subghz_ignore_list_test_load(const char* text) {
    const char* path = EXT_PATH(".tmp/unit_tests/ignored_protocols.txt");
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    const bool written = storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS) &&
                         (storage_file_write(file, text, strlen(text)) == strlen(text));
    storage_file_free(file);
    SubGhzIgnoreList* list = written ? subghz_ignore_list_alloc_from(path) : NULL;
    storage_simply_remove(storage, path);
    furi_record_close(RECORD_STORAGE);
    return list;
}

MU_TEST(subghz_ignore_list_load_test) {
    SubGhzIgnoreList* list = subghz_ignore_list_test_load(
        "Princeton\r\n\n  KeeLoq \nA protocol of some newer firmware version\nCAME");
    mu_check(list);
    const bool princeton = subghz_ignore_list_test_has(list, "Princeton");
    const bool keeloq = subghz_ignore_list_test_has(list, "KeeLoq");
    const bool came = subghz_ignore_list_test_has(list, "CAME");
    const bool other = subghz_ignore_list_test_has(list, "CAME TWEE");
    subghz_ignore_list_free(list);

    mu_assert(princeton, "Windows line ending");
    mu_assert(keeloq, "spaces around the name");
    mu_assert(came, "last line without a line ending");
    mu_check(!other);
}

// Every name has to come back from the file, or "Ignore all" would lose it
MU_TEST(subghz_ignore_list_all_names_test) {
    const size_t count = subghz_protocol_registry_count(&subghz_protocol_registry);
    FuriString* text = furi_string_alloc();
    for(size_t i = 0; i < count; i++) {
        furi_string_cat_printf(text, "%s\n", subghz_protocol_registry.items[i]->name);
    }
    SubGhzIgnoreList* list = subghz_ignore_list_test_load(furi_string_get_cstr(text));
    furi_string_free(text);
    mu_check(list);

    const char* lost = NULL;
    for(size_t i = 0; i < count; i++) {
        const SubGhzProtocol* protocol = subghz_protocol_registry.items[i];
        if(!subghz_ignore_list_get(list, protocol)) lost = protocol->name;
    }
    subghz_ignore_list_free(list);
    mu_assert(lost == NULL, lost);
}

MU_TEST(subghz_ignore_list_test) {
    // No such file: the list starts empty, and the user's own is not touched
    SubGhzIgnoreList* list = subghz_ignore_list_alloc_from(EXT_PATH(".tmp/unit_tests/none.txt"));
    const size_t count = subghz_protocol_registry_count(&subghz_protocol_registry);
    mu_check(subghz_ignore_list_is_empty(list));

    // Each one alone, so that none of them marks another
    for(size_t i = 0; i < count; i++) {
        subghz_ignore_list_set(list, subghz_protocol_registry.items[i], true);
        for(size_t j = 0; j < count; j++) {
            mu_assert_int_eq(
                i == j, subghz_ignore_list_get(list, subghz_protocol_registry.items[j]));
        }
        mu_check(!subghz_ignore_list_is_empty(list));
        subghz_ignore_list_set(list, subghz_protocol_registry.items[i], false);
    }

    // What a lookup returns for a name this firmware does not have
    subghz_ignore_list_set(list, NULL, true);
    mu_check(!subghz_ignore_list_get(list, NULL));
    mu_check(subghz_ignore_list_is_empty(list));

    subghz_ignore_list_free(list);
}

static void subghz_bin_raw_test_callback(SubGhzProtocolDecoderBase* decoder, void* context) {
    UNUSED(decoder);
    (*(uint32_t*)context)++;
}

static SubGhzProtocolDecoderBase* subghz_bin_raw_test_alloc(uint32_t* found) {
    SubGhzProtocolDecoderBase* decoder =
        subghz_protocol_registry_get_by_name(
            &subghz_protocol_registry, SUBGHZ_PROTOCOL_BIN_RAW_NAME)
            ->decoder->alloc(environment_handler);
    decoder->callback = subghz_bin_raw_test_callback;
    decoder->context = found;
    return decoder;
}

static void subghz_bin_raw_test_rssi(SubGhzProtocolDecoderBase* decoder, float rssi) {
    subghz_protocol_decoder_bin_raw_data_input_rssi((SubGhzProtocolDecoderBinRAW*)decoder, rssi);
}

static void
    subghz_bin_raw_test_feed(SubGhzProtocolDecoderBase* decoder, uint32_t count, uint32_t low) {
    for(uint32_t i = 0; i < count; i++) {
        const bool level = i % 2 == 0;
        decoder->protocol->decoder->feed(decoder, level, level ? 400 : low);
    }
}

// Read resets this decoder when another one names the signal
MU_TEST(subghz_bin_raw_reset_while_recording_test) {
    uint32_t found = 0;
    SubGhzProtocolDecoderBase* decoder = subghz_bin_raw_test_alloc(&found);
    uint32_t after[3];
    for(size_t i = 0; i < COUNT_OF(after); i++) {
        subghz_bin_raw_test_rssi(decoder, -100);
        subghz_bin_raw_test_rssi(decoder, -40);
        subghz_bin_raw_test_feed(decoder, 200, 400);
        if(i == 1) {
            decoder->protocol->decoder->reset(decoder);
            // Still on the air: the rest of the signal must not be recorded
            subghz_bin_raw_test_rssi(decoder, -40);
            subghz_bin_raw_test_rssi(decoder, -40);
            subghz_bin_raw_test_feed(decoder, 200, 400);
        }
        subghz_bin_raw_test_rssi(decoder, -100);
        after[i] = found;
    }
    decoder->protocol->decoder->free(decoder);

    mu_assert_int_eq(1, after[0]);
    mu_assert_int_eq(1, after[1]);
    mu_assert_int_eq(2, after[2]);
}

MU_TEST(subghz_bin_raw_uneven_gaps_test) {
    uint32_t found = 0;
    SubGhzProtocolDecoderBase* decoder = subghz_bin_raw_test_alloc(&found);

    // Only the first gap is close to their running average, so nothing is before the last one
    subghz_bin_raw_test_rssi(decoder, -100);
    subghz_bin_raw_test_rssi(decoder, -40);
    for(uint32_t i = 0; i < 200; i++) {
        const bool level = i % 2 == 0;
        uint32_t duration = level ? 400 : 1200;
        if(i == 0) duration = 10000;
        if(i == 40 || i == 80) duration = 12400;
        decoder->protocol->decoder->feed(decoder, level, duration);
    }
    subghz_bin_raw_test_rssi(decoder, -100);
    const uint32_t nothing_before_gap = found;

    // 20% of these gaps does not fit in 16 bits
    subghz_bin_raw_test_rssi(decoder, -40);
    for(uint32_t i = 0; i < 200; i++) {
        const bool level = i % 2 == 0;
        uint32_t duration = level ? 400 : 1200;
        if(i % 32 == 31) duration = i == 31 ? 330000 : 360000;
        decoder->protocol->decoder->feed(decoder, level, duration);
    }
    subghz_bin_raw_test_rssi(decoder, -100);
    decoder->protocol->decoder->free(decoder);

    mu_assert_int_eq(0, nothing_before_gap);
    mu_assert_int_eq(1, found);
}

static int32_t subghz_bin_raw_test_reset_thread(void* context) {
    SubGhzProtocolDecoderBase* decoder = context;
    // Into the analysis of a full buffer, estimated to take 4 ms or more
    furi_delay_tick(2);
    decoder->protocol->decoder->reset(decoder);
    return 0;
}

// Frames with a gap after them. The durations before them, each used once, fill the classes of the
// analysis: sorting then takes so long that the reset lands before the search for the last gap
static void subghz_bin_raw_test_feed_gaps(SubGhzProtocolDecoderBase* decoder, uint32_t count) {
    const uint32_t longest = 17;
    uint32_t gap = 3000;
    for(uint32_t i = 0; i < count; i++) {
        const bool level = i % 2 == 0;
        uint32_t duration = level ? 400 : 1200;
        if(i < longest) {
            duration = gap;
            gap = gap * 13 / 10;
        } else if((i - longest) % 50 == 48) {
            duration = gap;
        }
        decoder->protocol->decoder->feed(decoder, level, duration);
    }
}

// The analysis runs on the thread of the app, and the radio thread can reset the decoder meanwhile
MU_TEST(subghz_bin_raw_reset_while_analysing_test) {
    uint32_t found = 0;
    SubGhzProtocolDecoderBase* decoder = subghz_bin_raw_test_alloc(&found);
    FuriThread* thread =
        furi_thread_alloc_ex("BinRawReset", 1024, subghz_bin_raw_test_reset_thread, decoder);
    furi_thread_set_priority(thread, FuriThreadPriorityHighest);
    static const uint32_t expected[] = {1, 1, 2, 2};
    size_t i = 0;
    for(; i < COUNT_OF(expected); i++) {
        const bool gaps = i >= 2;
        const bool reset = i % 2 == 1;
        subghz_bin_raw_test_rssi(decoder, -100);
        subghz_bin_raw_test_rssi(decoder, -40);
        if(gaps) {
            subghz_bin_raw_test_feed_gaps(decoder, 2048);
        } else {
            subghz_bin_raw_test_feed(decoder, 2048, 1200);
        }
        if(reset) furi_thread_start(thread);
        subghz_bin_raw_test_rssi(decoder, -100);
        if(reset) furi_thread_join(thread);
        // The reset did not cancel the entry. Stop here: a round with gaps could then read outside
        // the buffer and reboot
        if(found != expected[i]) break;
    }
    furi_thread_free(thread);
    decoder->protocol->decoder->free(decoder);

    mu_assert_int_eq(COUNT_OF(expected), i);
}

MU_TEST_SUITE(subghz) {
    subghz_test_init();
    MU_RUN_TEST(subghz_device_registry_test);
    MU_RUN_TEST(subghz_device_begin_internal_test);
    MU_RUN_TEST(subghz_keystore_test);
    MU_RUN_TEST(subghz_generic_hex_u64_test);

    MU_RUN_TEST(subghz_hal_async_tx_test);
    MU_RUN_TEST(subghz_encoder_bin_raw_upload_size_test);

    MU_RUN_TEST(subghz_decoder_came_atomo_test);
    MU_RUN_TEST(subghz_decoder_came_test);
    MU_RUN_TEST(subghz_decoder_proteco_test);
    MU_RUN_TEST(subghz_decoder_proteco_b_test);
    MU_RUN_TEST(subghz_decoder_proteco_c_test);
    MU_RUN_TEST(subghz_decoder_came_twee_test);
    MU_RUN_TEST(subghz_decoder_faac_slh_test);
    MU_RUN_TEST(subghz_decoder_gate_tx_test);
    MU_RUN_TEST(subghz_decoder_hormann_hsm_test);
    MU_RUN_TEST(subghz_decoder_ido_test);
    MU_RUN_TEST(subghz_decoder_keeloq_test);
    MU_RUN_TEST(subghz_decoder_nero_radio_test);
    MU_RUN_TEST(subghz_decoder_nero_sketch_test);
    MU_RUN_TEST(subghz_decoder_nice_flo_test);
    MU_RUN_TEST(subghz_decoder_nice_flor_s_test);
    MU_RUN_TEST(subghz_decoder_princeton_test);
    MU_RUN_TEST(subghz_decoder_somfy_keytis_test);
    MU_RUN_TEST(subghz_decoder_somfy_telis_test);
    MU_RUN_TEST(subghz_decoder_linear_test);
    MU_RUN_TEST(subghz_decoder_linear_delta3_test);
    MU_RUN_TEST(subghz_decoder_megacode_test);
    MU_RUN_TEST(subghz_decoder_secplus_v1_test);
    MU_RUN_TEST(subghz_decoder_secplus_v2_test);
    MU_RUN_TEST(subghz_decoder_holtek_test);
    MU_RUN_TEST(subghz_decoder_power_smart_test);
    MU_RUN_TEST(subghz_decoder_marantec_test);
    MU_RUN_TEST(subghz_decoder_bett_test);
    MU_RUN_TEST(subghz_decoder_doitrand_test);
    MU_RUN_TEST(subghz_decoder_phoenix_v2_test);
    MU_RUN_TEST(subghz_decoder_honeywell_wdb_test);
    MU_RUN_TEST(subghz_decoder_magellan_test);
    MU_RUN_TEST(subghz_decoder_intertechno_v3_test);
    MU_RUN_TEST(subghz_decoder_clemsa_test);
    MU_RUN_TEST(subghz_decoder_ansonic_test);
    MU_RUN_TEST(subghz_decoder_smc5326_test);
    MU_RUN_TEST(subghz_decoder_holtek_ht12x_test);
    MU_RUN_TEST(subghz_decoder_dooya_test);
    MU_RUN_TEST(subghz_decoder_aok_test);
    MU_RUN_TEST(subghz_decoder_alutech_at_4n_test);
    MU_RUN_TEST(subghz_decoder_nice_one_test);
    MU_RUN_TEST(subghz_decoder_kinggates_stylo4k_test);
    MU_RUN_TEST(subghz_decoder_mastercode_test);
    MU_RUN_TEST(subghz_decoder_dickert_test);
    MU_RUN_TEST(subghz_decoder_roger_test);
    MU_RUN_TEST(subghz_decoder_telcoma_edge_test);
    MU_RUN_TEST(subghz_decoder_telcoma_edge_ch_test);
    MU_RUN_TEST(subghz_decoder_hollarm_test);
    MU_RUN_TEST(subghz_decoder_reversrb2_test);
    MU_RUN_TEST(subghz_decoder_gangqi_test);
    MU_RUN_TEST(subghz_decoder_hay21_test);
    MU_RUN_TEST(subghz_decoder_feron_test);
    MU_RUN_TEST(subghz_decoder_legrand_test);
    MU_RUN_TEST(subghz_decoder_marantec24_test);
    MU_RUN_TEST(subghz_decoder_freezer_test);
    MU_RUN_TEST(subghz_decoder_elplast_test);

    MU_RUN_TEST(subghz_encoder_princeton_test);
    MU_RUN_TEST(subghz_encoder_came_test);
    MU_RUN_TEST(subghz_encoder_proteco_test);
    MU_RUN_TEST(subghz_encoder_proteco_edit_button_test);
    MU_RUN_TEST(subghz_encoder_came_twee_test);
    MU_RUN_TEST(subghz_encoder_gate_tx_test);
    MU_RUN_TEST(subghz_encoder_nice_flo_test);
    MU_RUN_TEST(subghz_encoder_keeloq_test);
    MU_RUN_TEST(subghz_encoder_linear_test);
    MU_RUN_TEST(subghz_encoder_linear_delta3_test);
    MU_RUN_TEST(subghz_encoder_megacode_test);
    MU_RUN_TEST(subghz_encoder_holtek_test);
    MU_RUN_TEST(subghz_encoder_secplus_v1_test);
    MU_RUN_TEST(subghz_encoder_secplus_v2_test);
    MU_RUN_TEST(subghz_encoder_power_smart_test);
    MU_RUN_TEST(subghz_encoder_marantec_test);
    MU_RUN_TEST(subghz_encoder_bett_test);
    MU_RUN_TEST(subghz_encoder_doitrand_test);
    MU_RUN_TEST(subghz_encoder_phoenix_v2_test);
    MU_RUN_TEST(subghz_encoder_honeywell_wdb_test);
    MU_RUN_TEST(subghz_encoder_magellan_test);
    MU_RUN_TEST(subghz_encoder_intertechno_v3_test);
    MU_RUN_TEST(subghz_encoder_clemsa_test);
    MU_RUN_TEST(subghz_encoder_ansonic_test);
    MU_RUN_TEST(subghz_encoder_smc5326_test);
    MU_RUN_TEST(subghz_encoder_holtek_ht12x_test);
    MU_RUN_TEST(subghz_encoder_dooya_test);
    MU_RUN_TEST(subghz_encoder_aok_test);
    MU_RUN_TEST(subghz_encoder_mastercode_test);
    MU_RUN_TEST(subghz_encoder_dickert_test);
    MU_RUN_TEST(subghz_encoder_feron_test);
    MU_RUN_TEST(subghz_encoder_roger_test);
    MU_RUN_TEST(subghz_encoder_gangqi_test);
    MU_RUN_TEST(subghz_encoder_marantec24_test);
    MU_RUN_TEST(subghz_encoder_freezer_test);
    MU_RUN_TEST(subghz_encoder_hollarm_test);
    MU_RUN_TEST(subghz_encoder_reversrb2_test);
    MU_RUN_TEST(subghz_encoder_legrand_test);
    MU_RUN_TEST(subghz_encoder_elplast_test);

    MU_RUN_TEST(subghz_keeloq_manufacture_name_lifetime_test);
    MU_RUN_TEST(subghz_random_test);
    MU_RUN_TEST(subghz_ignore_list_test);
    MU_RUN_TEST(subghz_ignore_list_load_test);
    MU_RUN_TEST(subghz_ignore_list_all_names_test);
    MU_RUN_TEST(subghz_bin_raw_uneven_gaps_test);
    MU_RUN_TEST(subghz_bin_raw_reset_while_recording_test);
    MU_RUN_TEST(subghz_bin_raw_reset_while_analysing_test);
    subghz_test_deinit();
}

int run_minunit_test_subghz(void) {
    MU_RUN_SUITE(subghz);
    return MU_EXIT_CODE;
}

TEST_API_DEFINE(run_minunit_test_subghz)
