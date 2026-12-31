#include <furi.h>
#include <furi_hal_resources.h>
#include "../test.h" // IWYU pragma: keep

#include <ibutton/ibutton_key_i.h>
#include <ibutton/ibutton_worker.h>
#include <ibutton/ibutton_protocols.h>
#include <ibutton/ibutton_write_targets_i.h>
#include <ibutton/protocols/blanks/rw057cm.h>
#include <ibutton/protocols/blanks/rw1990.h>
#include <ibutton/protocols/blanks/tm01x.h>
#include <ibutton/protocols/misc/protocol_group_misc_defs.h>
#include <storage/storage.h>
#include <toolbox/protocols/protocol_dict.h>

#define IBUTTON_TEST_DIR  EXT_PATH(".tmp/unit_tests/ibutton")
#define IBUTTON_TEST_FILE IBUTTON_TEST_DIR "/key.ibtn"
#define IBUTTON_TEST_COPY IBUTTON_TEST_DIR "/copy.ibtn"

// The longest frame is under 80 levels, and Metakom takes a frame to measure its period
#define IBUTTON_TEST_LEVELS_MAX 400

// Two keys whose TM01x writes were captured from a TMD-5S
static const uint8_t test_cyfral[] = {0x93, 0xBB};
static const uint8_t test_metakom[] = {0xBE, 0x60, 0x05, 0x9F};

static iButtonProtocols* protocols;

static void ibutton_test_setup(void) {
    protocols = ibutton_protocols_alloc();
}

static void ibutton_test_teardown(void) {
    ibutton_protocols_free(protocols);
}

static iButtonKey* ibutton_test_key_alloc(const char* protocol_name) {
    const iButtonProtocolId id = ibutton_protocols_get_id_by_name(protocols, protocol_name);
    furi_check(id != iButtonProtocolIdInvalid);

    iButtonKey* key = ibutton_key_alloc(0);
    ibutton_key_set_protocol_id(key, id);

    return key;
}

// Encodes the code, feeds it to every decoder and expects the same code back
static bool ibutton_test_round_trip(ProtocolId id, const uint8_t* code) {
    ProtocolDict* dict = protocol_dict_alloc(ibutton_protocols_misc_dict, iButtonProtocolMiscMax);
    const size_t size = protocol_dict_get_data_size(dict, id);
    ProtocolId decoded = PROTOCOL_NO;
    uint8_t data[sizeof(uint32_t)] = {0};

    protocol_dict_set_data(dict, id, code, size);
    protocol_dict_encoder_start(dict, id);

    // Kept first: the encoder and the decoder of a protocol share its data. Equal levels in a row
    // are one on the wire, as the Metakom sync after a bit's low.
    LevelDuration* levels = malloc(sizeof(LevelDuration) * IBUTTON_TEST_LEVELS_MAX);
    size_t count = 0;
    for(size_t i = 0; i < IBUTTON_TEST_LEVELS_MAX; i++) {
        const LevelDuration next = protocol_dict_encoder_yield(dict, id);
        const bool level = level_duration_get_level(next);
        if(count && level_duration_get_level(levels[count - 1]) == level) {
            levels[count - 1].duration += level_duration_get_duration(next);
        } else {
            levels[count++] = next;
        }
    }

    protocol_dict_decoders_start(dict);
    for(size_t i = 0; i < count && decoded == PROTOCOL_NO; i++) {
        decoded = protocol_dict_decoders_feed(
            dict, level_duration_get_level(levels[i]), level_duration_get_duration(levels[i]));
    }

    if(decoded == id) protocol_dict_get_data(dict, id, data, size);

    free(levels);
    protocol_dict_free(dict);

    return decoded == id && memcmp(data, code, size) == 0;
}

MU_TEST(ibutton_test_cyfral_round_trip) {
    // Every value of each byte, and every 2-bit symbol in each place
    for(uint32_t i = 0; i <= UINT8_MAX; i++) {
        const uint8_t code[] = {i, ~i};
        mu_assert(ibutton_test_round_trip(iButtonProtocolMiscCyfral, code), "Cyfral code lost");
    }
    mu_check(ibutton_test_round_trip(iButtonProtocolMiscCyfral, test_cyfral));
}

MU_TEST(ibutton_test_metakom_round_trip) {
    static const uint8_t codes[][4] = {
        {0x8D, 0x6A, 0x4B, 0x17},
        {0x00, 0x00, 0x00, 0x03},
        {0xFF, 0x00, 0xFF, 0x00},
        {0x81, 0x42, 0x24, 0x18},
    };

    for(size_t i = 0; i < COUNT_OF(codes); i++) {
        mu_assert(
            ibutton_test_round_trip(iButtonProtocolMiscMetakom, codes[i]), "Metakom code lost");
    }
    mu_check(ibutton_test_round_trip(iButtonProtocolMiscMetakom, test_metakom));
}

MU_TEST(ibutton_test_metakom_odd_parity) {
    iButtonKey* key = ibutton_test_key_alloc("Metakom");
    uint8_t* data = ibutton_key_get_protocol_data(key);

    memcpy(data, test_metakom, sizeof(test_metakom));
    const bool even_valid = ibutton_protocols_is_valid(protocols, key);
    const bool even_writable = ibutton_protocols_is_writable(protocols, key);

    bool odd_valid = false;
    bool odd_writable = false;
    for(size_t i = 0; i < sizeof(test_metakom); i++) {
        data[i] ^= 0x01;
        odd_valid |= ibutton_protocols_is_valid(protocols, key);
        odd_writable |= ibutton_protocols_is_writable(protocols, key);
        data[i] ^= 0x01;
    }

    ibutton_key_free(key);

    mu_check(even_valid);
    mu_check(even_writable);
    mu_check(!odd_valid);
    mu_check(!odd_writable);
}

// People write such a ROM on purpose, so unlike a Metakom code with odd parity it has its blanks
MU_TEST(ibutton_test_dallas_bad_crc) {
    iButtonKey* key = ibutton_test_key_alloc("DS1990");
    const iButtonWriteTargetMask good = ibutton_protocols_get_write_targets(protocols, key);

    uint8_t* rom = ibutton_key_get_protocol_data(key);
    rom[0] = 0x01;
    const bool valid = ibutton_protocols_is_valid(protocols, key);
    const bool writable = ibutton_protocols_is_writable(protocols, key);
    const iButtonWriteTargetMask bad = ibutton_protocols_get_write_targets(protocols, key);
    ibutton_key_free(key);

    mu_check(!valid);
    mu_check(writable);
    mu_assert_int_eq(good, bad);
}

MU_TEST(ibutton_test_tm01x_image) {
    static const uint8_t cyfral[] = {0x1D, 0xED, 0xED, 0xB7, 0xE0, 0x00, 0x00, 0x00};
    static const uint8_t metakom[] = {0x29, 0xF0, 0x56, 0x0B, 0xE0, 0x00, 0x00, 0x00};
    uint8_t image[IBUTTON_BLANK_ROM_SIZE];

    tm01x_make_image(image, iButtonBlankKeyTypeCyfral, test_cyfral);
    mu_assert_mem_eq(cyfral, image, sizeof(image));

    tm01x_make_image(image, iButtonBlankKeyTypeMetakom, test_metakom);
    mu_assert_mem_eq(metakom, image, sizeof(image));
}

MU_TEST(ibutton_test_rw057cm_rom) {
    // Blanks holding these ROMs were read as these codes on hardware
    static const uint8_t cyfral_code[] = {0x12, 0x34};
    static const uint8_t cyfral[] = {0x01, 0x12, 0x34, 0x01, 0x00, 0x00, 0x00, 0x1C};
    static const uint8_t metakom_code[] = {0x8D, 0x6A, 0x4B, 0x17};
    static const uint8_t metakom[] = {0x01, 0x8D, 0x6A, 0x4B, 0x17, 0x00, 0x00, 0x75};
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];

    rw057cm_make_rom(rom, iButtonBlankKeyTypeCyfral, cyfral_code);
    mu_assert_mem_eq(cyfral, rom, sizeof(rom));

    rw057cm_make_rom(rom, iButtonBlankKeyTypeMetakom, metakom_code);
    mu_assert_mem_eq(metakom, rom, sizeof(rom));
}

MU_TEST(ibutton_test_write_targets) {
    const iButtonWriteTargetMask tm2004 = IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetTM2004);
    const iButtonWriteTargetMask tm01x = IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetTM01x);
    const iButtonWriteTargetMask rw1990 = IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetRW1990_1) |
                                          IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetRW1990_2);
    const iButtonWriteTargetMask rw057cm = IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetRW057CM);
    const iButtonWriteTargetMask arctic_bear =
        IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetArcticBear);
    const struct {
        const char* protocol;
        iButtonWriteTargetMask targets;
    } expected[] = {
        {"DS1990", rw1990 | tm2004 | tm01x | arctic_bear},
        {"DS1420", rw1990 | tm2004},
        {"DS1971", tm2004},
        {"DS1992", tm2004},
        {"DS1996", tm2004},
        {"DSGeneric", tm2004 | tm01x},
        {"Cyfral", tm01x | rw057cm},
        {"Metakom", tm01x | rw057cm},
    };

    // A protocol added without a row here
    mu_assert_int_eq(ibutton_protocols_get_protocol_count(), COUNT_OF(expected));

    iButtonWriteTargetMask dallas = 0;
    for(size_t i = 0; i < COUNT_OF(expected); i++) {
        iButtonKey* key = ibutton_test_key_alloc(expected[i].protocol);
        const iButtonWriteTargetMask targets = ibutton_protocols_get_write_targets(protocols, key);
        ibutton_key_free(key);

        mu_assert_int_eq(expected[i].targets, targets);
        if(strncmp(expected[i].protocol, "DS", 2) == 0) dallas |= targets;
    }

    // Equal: no Dallas protocol names a blank that cannot take it, and every blank that can is named
    mu_assert_int_eq(ibutton_write_targets_for_key_type(iButtonBlankKeyTypeDallas), dallas);
    mu_assert_int_eq(0, ibutton_write_targets_for_key_type(iButtonBlankKeyTypeNone));

    mu_assert_int_eq(IBUTTON_WRITE_TARGET_MASK_ALL, ibutton_write_targets_default());
}

typedef struct {
    bool announced;
    bool polled;
} iButtonTestWriteLog;

static void ibutton_test_target_announced(iButtonWriteTarget target, void* context) {
    UNUSED(target);
    iButtonTestWriteLog* log = context;
    log->announced = true;
}

static bool ibutton_test_aborted(void* context) {
    iButtonTestWriteLog* log = context;
    log->polled = true;
    return true;
}

// Only writes that must stop before the first blank: whatever is on the reader is left as it is
MU_TEST(ibutton_test_write_refused) {
    iButtonTestWriteLog log = {0};
    iButtonWriteTargetContext write_ctx = {
        .target_cb = ibutton_test_target_announced,
        .context = &log,
    };

    iButtonKey* key = ibutton_test_key_alloc("DS1990");
    const bool no_target = ibutton_protocols_write_id_targets(protocols, key, &write_ctx);

    write_ctx.mask = IBUTTON_WRITE_TARGET_MASK_ALL;
    write_ctx.abort_cb = ibutton_test_aborted;
    const bool aborted = ibutton_protocols_write_id_targets(protocols, key, &write_ctx);
    const bool abort_polled = log.polled;
    ibutton_key_free(key);

    key = ibutton_test_key_alloc("Metakom");
    uint8_t* data = ibutton_key_get_protocol_data(key);
    data[0] = 0x01;
    log.polled = false;
    const bool odd_parity = ibutton_protocols_write_id_targets(protocols, key, &write_ctx);
    ibutton_key_free(key);

    mu_check(!no_target);
    mu_check(!aborted);
    mu_check(abort_polled);
    mu_check(!odd_parity);
    // Refused for its parity, before there was anything to abort
    mu_check(!log.polled);
    mu_check(!log.announced);
}

// A line held low looks like a blank that reset and never answers again. Not on the iButton pin, so
// a key on the reader is left as it is.
MU_TEST(ibutton_test_low_power_silent) {
    static const uint8_t rom[] = {0x01, 0x12, 0x34, 0x01, 0x00, 0x00, 0x00, 0x1C};
    iButtonTestWriteLog log = {0};
    iButtonWriteTargetContext write_ctx = {.context = &log};

    OneWireHost* host = onewire_host_alloc(&gpio_ext_pc3);
    onewire_host_start(host);
    furi_hal_gpio_init(&gpio_ext_pc3, GpioModeOutputOpenDrain, GpioPullDown, GpioSpeedLow);

    uint32_t start = furi_get_tick();
    const iButtonBlankWriteResult silent =
        rw1990_write_v1(host, iButtonBlankKeyTypeDallas, rom, &write_ctx);
    const uint32_t silent_ms = furi_get_tick() - start;

    write_ctx.abort_cb = ibutton_test_aborted;
    start = furi_get_tick();
    const iButtonBlankWriteResult aborted =
        rw1990_write_v1(host, iButtonBlankKeyTypeDallas, rom, &write_ctx);
    const uint32_t aborted_ms = furi_get_tick() - start;

    onewire_host_stop(host);
    onewire_host_free(host);

    // Not Unfinished: no other blank type would be tried
    mu_assert_int_eq(iButtonBlankWriteFailed, silent);
    mu_assert_int_eq(iButtonBlankWriteFailed, aborted);
    // The rests add up to 375 ms
    mu_check(silent_ms >= 300 && silent_ms < 1000);
    mu_check(log.polled);
    mu_check(aborted_ms < 200);
}

MU_TEST(ibutton_test_write_order) {
    iButtonWriteTargetMask seen = 0;

    for(size_t i = 0; i < iButtonWriteTargetMax; i++) {
        const iButtonWriteTarget target = ibutton_write_target_by_order(i);
        mu_check(target < iButtonWriteTargetMax);
        mu_check(!(seen & IBUTTON_WRITE_TARGET_BIT(target)));
        mu_check(strlen(ibutton_write_target_name(target)) > 0);
        seen |= IBUTTON_WRITE_TARGET_BIT(target);
    }

    mu_assert_int_eq(iButtonWriteTargetArcticBear, ibutton_write_target_by_order(0));
    mu_assert_int_eq(
        iButtonWriteTargetRW057CM, ibutton_write_target_by_order(iButtonWriteTargetMax - 1));
}

MU_TEST(ibutton_test_key_size) {
    const struct {
        const char* protocol;
        size_t size_min;
    } expected[] = {
        {"DS1996", 8 + 8192},
        {"DS1992", 8 + 128},
        {"DS1971", 8 + 32},
        {"DS1990", 8},
        {"Metakom", 4},
        {"Cyfral", 2},
    };

    // Smaller than any of them: apps pass their own idea of the size
    iButtonKey* key = ibutton_key_alloc(1);
    bool sized = true;

    for(size_t i = 0; i < COUNT_OF(expected); i++) {
        const iButtonProtocolId id =
            ibutton_protocols_get_id_by_name(protocols, expected[i].protocol);
        ibutton_key_set_protocol_id(key, id);

        // The state of an emulation comes on top
        const size_t size = ibutton_key_get_protocol_data_size(key);
        sized &= size >= expected[i].size_min && size < expected[i].size_min + 64;
        memset(ibutton_key_get_protocol_data(key), 0xA5, size);
    }

    ibutton_key_free(key);

    mu_check(sized);
    mu_check(ibutton_protocols_get_max_data_size(protocols) >= expected[0].size_min);
}

MU_TEST(ibutton_test_key_protocol_change) {
    iButtonKey* key = ibutton_test_key_alloc("Cyfral");
    memcpy(ibutton_key_get_protocol_data(key), test_cyfral, sizeof(test_cyfral));

    // Growing keeps the data and zeroes the rest
    const iButtonProtocolId metakom = ibutton_protocols_get_id_by_name(protocols, "Metakom");
    ibutton_key_set_protocol_id(key, metakom);
    const uint8_t grown[] = {test_cyfral[0], test_cyfral[1], 0x00, 0x00};
    const uint8_t* data = ibutton_key_get_protocol_data(key);
    const bool kept = memcmp(data, grown, sizeof(grown)) == 0;

    // Shrinking keeps what fits
    ibutton_key_set_protocol_id(key, ibutton_protocols_get_id_by_name(protocols, "Cyfral"));
    const bool shrunk =
        memcmp(ibutton_key_get_protocol_data(key), test_cyfral, sizeof(test_cyfral)) == 0;
    ibutton_key_set_protocol_id(key, metakom);
    data = ibutton_key_get_protocol_data(key);

    // Apps hold a pointer to the data and set the same id again
    ibutton_key_set_protocol_id(key, metakom);
    const bool stable = ibutton_key_get_protocol_data(key) == data;

    ibutton_key_reset(key);
    const iButtonProtocolId reset_id = ibutton_key_get_protocol_id(key);
    ibutton_key_set_protocol_id(key, metakom);
    static const uint8_t zeroes[sizeof(grown)] = {0};
    const bool cleared = memcmp(ibutton_key_get_protocol_data(key), zeroes, sizeof(zeroes)) == 0;

    ibutton_key_free(key);

    mu_check(kept);
    mu_check(shrunk);
    mu_check(stable);
    mu_assert_int_eq(iButtonProtocolIdInvalid, reset_id);
    mu_check(cleared);
}

// Setting a callback crashes unless the worker is idle, and freeing the key must be safe by then
MU_TEST(ibutton_test_worker_stop) {
    iButtonWorker* worker = ibutton_worker_alloc(protocols);
    ibutton_worker_start_thread(worker);

    for(size_t i = 0; i < 3; i++) {
        iButtonKey* key = ibutton_key_alloc(0);
        ibutton_worker_read_start(worker, key);
        furi_delay_ms(150); // past its first 100 ms wait, into a read
        ibutton_worker_stop(worker);
        ibutton_worker_read_set_callback(worker, NULL, NULL);
        ibutton_key_free(key);
    }

    // Stopping an idle worker returns too
    ibutton_worker_stop(worker);

    ibutton_worker_stop_thread(worker);
    ibutton_worker_free(worker);
    mu_check(true);
}

static void ibutton_test_write_result(void* context, iButtonWorkerWriteResult result) {
    if(result == iButtonWorkerWriteNoEnabledTarget) furi_semaphore_release(context);
}

// No blank type enabled: the first tick reports it and leaves the reader alone
MU_TEST(ibutton_test_worker_first_write) {
    FuriSemaphore* reported = furi_semaphore_alloc(1, 0);
    iButtonKey* key = ibutton_test_key_alloc("DS1990");
    iButtonWorker* worker = ibutton_worker_alloc(protocols);
    ibutton_worker_set_write_targets(worker, 0);
    ibutton_worker_write_set_callback(worker, ibutton_test_write_result, reported);
    ibutton_worker_start_thread(worker);

    // Twice: every write starts soon, not only the worker's first
    bool in_time = true;
    for(size_t i = 0; i < 2 && in_time; i++) {
        const uint32_t start = furi_get_tick();
        ibutton_worker_write_id_start(worker, key);
        // 100 ms and up to ~150 ms of 5 V retries; it used to be a second
        in_time = furi_semaphore_acquire(reported, 600) == FuriStatusOk &&
                  furi_get_tick() - start >= 90;
        ibutton_worker_stop(worker);
    }

    ibutton_worker_stop_thread(worker);
    ibutton_worker_free(worker);
    ibutton_key_free(key);
    furi_semaphore_free(reported);

    mu_check(in_time);
}

static bool ibutton_test_files_equal(Storage* storage, const char* path_a, const char* path_b) {
    File* a = storage_file_alloc(storage);
    File* b = storage_file_alloc(storage);
    uint8_t chunk_a[64];
    uint8_t chunk_b[64];
    bool equal = storage_file_open(a, path_a, FSAM_READ, FSOM_OPEN_EXISTING) &&
                 storage_file_open(b, path_b, FSAM_READ, FSOM_OPEN_EXISTING) &&
                 storage_file_size(a) > 0 && storage_file_size(a) == storage_file_size(b);

    while(equal) {
        const size_t size = storage_file_read(a, chunk_a, sizeof(chunk_a));
        equal = storage_file_read(b, chunk_b, sizeof(chunk_b)) == size &&
                memcmp(chunk_a, chunk_b, size) == 0;
        if(size < sizeof(chunk_a)) break;
    }

    storage_file_free(b);
    storage_file_free(a);

    return equal;
}

// Saves the loaded key again: the files hold all a key has, its memory included
static bool ibutton_test_file_round_trip(Storage* storage, iButtonProtocolId id) {
    iButtonKey* saved = ibutton_key_alloc(0);
    iButtonKey* loaded = ibutton_key_alloc(0);

    ibutton_key_set_protocol_id(saved, id);
    uint8_t* data = ibutton_key_get_protocol_data(saved);
    const size_t size = ibutton_key_get_protocol_data_size(saved);
    for(size_t i = 0; i < size; i++) {
        data[i] = 0x11 + i * 7 + (i >> 8);
    }

    const bool success = ibutton_protocols_save(protocols, saved, IBUTTON_TEST_FILE) &&
                         ibutton_protocols_load(protocols, loaded, IBUTTON_TEST_FILE) &&
                         ibutton_key_get_protocol_id(loaded) == id &&
                         ibutton_protocols_save(protocols, loaded, IBUTTON_TEST_COPY) &&
                         ibutton_test_files_equal(storage, IBUTTON_TEST_FILE, IBUTTON_TEST_COPY);

    // Two empty saves would be equal too
    iButtonEditableData saved_rom;
    iButtonEditableData loaded_rom;
    bool same_rom = false;
    if(success) {
        ibutton_protocols_get_editable_data(protocols, saved, &saved_rom);
        ibutton_protocols_get_editable_data(protocols, loaded, &loaded_rom);
        same_rom = memcmp(saved_rom.ptr, loaded_rom.ptr, saved_rom.size) == 0;
    }

    ibutton_key_free(loaded);
    ibutton_key_free(saved);

    return same_rom;
}

static bool ibutton_test_load_text(Storage* storage, iButtonKey* key, const char* text) {
    File* file = storage_file_alloc(storage);
    const size_t size = strlen(text);
    const bool written =
        storage_file_open(file, IBUTTON_TEST_FILE, FSAM_WRITE, FSOM_CREATE_ALWAYS) &&
        storage_file_write(file, text, size) == size;
    storage_file_free(file);

    return written && ibutton_protocols_load(protocols, key, IBUTTON_TEST_FILE);
}

MU_TEST(ibutton_test_file_v1) {
    static const uint8_t rom[] = {0x01, 0x12, 0x34, 0x01, 0x00, 0x00, 0x00, 0x1C};
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkdir(storage, IBUTTON_TEST_DIR);
    iButtonKey* key = ibutton_key_alloc(0);

    const bool loaded = ibutton_test_load_text(
        storage,
        key,
        "Filetype: Flipper iButton key\nVersion: 1\nKey type: Dallas\n"
        "Data: 01 12 34 01 00 00 00 1C\n");
    const bool same = loaded && memcmp(ibutton_key_get_protocol_data(key), rom, sizeof(rom)) == 0;
    const bool unknown = ibutton_test_load_text(
        storage, key, "Filetype: Flipper iButton key\nVersion: 1\nKey type: Nope\nData: 01\n");

    ibutton_key_free(key);
    storage_simply_remove_recursive(storage, IBUTTON_TEST_DIR);
    furi_record_close(RECORD_STORAGE);

    mu_check(loaded);
    mu_check(same);
    mu_check(!unknown);
}

MU_TEST(ibutton_test_file) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_remove_recursive(storage, IBUTTON_TEST_DIR);
    const bool dir_made = storage_simply_mkdir(storage, IBUTTON_TEST_DIR);

    const char* failed = NULL;
    for(uint32_t id = 0; id < ibutton_protocols_get_protocol_count() && !failed; id++) {
        if(!ibutton_test_file_round_trip(storage, id))
            failed = ibutton_protocols_get_name(protocols, id);
    }

    storage_simply_remove_recursive(storage, IBUTTON_TEST_DIR);
    furi_record_close(RECORD_STORAGE);

    mu_assert(dir_made, "Cannot create dir");
    mu_assert(!failed, failed);
}

MU_TEST_SUITE(ibutton_test_suite) {
    MU_SUITE_CONFIGURE(&ibutton_test_setup, &ibutton_test_teardown);

    MU_RUN_TEST(ibutton_test_cyfral_round_trip);
    MU_RUN_TEST(ibutton_test_metakom_round_trip);
    MU_RUN_TEST(ibutton_test_metakom_odd_parity);
    MU_RUN_TEST(ibutton_test_dallas_bad_crc);
    MU_RUN_TEST(ibutton_test_tm01x_image);
    MU_RUN_TEST(ibutton_test_rw057cm_rom);
    MU_RUN_TEST(ibutton_test_write_targets);
    MU_RUN_TEST(ibutton_test_write_order);
    MU_RUN_TEST(ibutton_test_write_refused);
    MU_RUN_TEST(ibutton_test_low_power_silent);
    MU_RUN_TEST(ibutton_test_key_size);
    MU_RUN_TEST(ibutton_test_key_protocol_change);
    MU_RUN_TEST(ibutton_test_worker_stop);
    MU_RUN_TEST(ibutton_test_worker_first_write);
    MU_RUN_TEST(ibutton_test_file);
    MU_RUN_TEST(ibutton_test_file_v1);
}

int run_minunit_test_ibutton(void) {
    MU_RUN_SUITE(ibutton_test_suite);
    return MU_EXIT_CODE;
}

TEST_API_DEFINE(run_minunit_test_ibutton)
