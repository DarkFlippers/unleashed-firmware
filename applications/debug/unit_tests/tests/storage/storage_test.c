#include "../test.h" // IWYU pragma: keep
#include <furi.h>
#include <storage/storage.h>
#include <furi_hal_rtc.h>

// DO NOT USE THIS IN PRODUCTION CODE
// This is a hack to access internal storage functions and definitions
#include <storage/storage_i.h>

#define UNIT_TESTS_RESOURCES_PATH(path) EXT_PATH("unit_tests/" path)
#define UNIT_TESTS_PATH(path)           EXT_PATH(".tmp/unit_tests/" path)

#define STORAGE_LOCKED_FILE UNIT_TESTS_PATH("locked_file.test")
#define STORAGE_LOCKED_DIR  STORAGE_INT_PATH_PREFIX

#define STORAGE_TEST_DIR UNIT_TESTS_PATH("test_dir")

static bool storage_file_create(Storage* storage, const char* path, const char* data) {
    File* file = storage_file_alloc(storage);
    bool result = false;
    do {
        if(!storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_NEW)) {
            break;
        }

        if(storage_file_write(file, data, strlen(data)) != strlen(data)) {
            break;
        }

        if(!storage_file_close(file)) {
            break;
        }

        result = true;
    } while(0);

    storage_file_free(file);
    return result;
}

static void storage_file_open_lock_setup(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    storage_simply_remove(storage, STORAGE_LOCKED_FILE);
    mu_check(storage_file_open(file, STORAGE_LOCKED_FILE, FSAM_WRITE, FSOM_CREATE_NEW));
    mu_check(storage_file_write(file, "0123", 4) == 4);
    mu_check(storage_file_close(file));
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
}

static void storage_file_open_lock_teardown(void) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    mu_check(storage_simply_remove(storage, STORAGE_LOCKED_FILE));
    furi_record_close(RECORD_STORAGE);
}

static int32_t storage_file_locker(void* ctx) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriSemaphore* semaphore = ctx;
    File* file = storage_file_alloc(storage);
    furi_check(storage_file_open(file, STORAGE_LOCKED_FILE, FSAM_READ_WRITE, FSOM_OPEN_EXISTING));
    furi_semaphore_release(semaphore);
    furi_delay_ms(1000);

    furi_check(storage_file_close(file));
    furi_record_close(RECORD_STORAGE);
    storage_file_free(file);
    return 0;
}

MU_TEST(storage_file_open_lock) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    bool result = false;
    FuriSemaphore* semaphore = furi_semaphore_alloc(1, 0);
    File* file = storage_file_alloc(storage);

    // file_locker thread start
    FuriThread* locker_thread =
        furi_thread_alloc_ex("StorageFileLocker", 2048, storage_file_locker, semaphore);
    furi_thread_start(locker_thread);

    // wait for file lock
    furi_semaphore_acquire(semaphore, FuriWaitForever);
    furi_semaphore_free(semaphore);

    result = storage_file_open(file, STORAGE_LOCKED_FILE, FSAM_READ_WRITE, FSOM_OPEN_EXISTING);
    storage_file_close(file);

    // file_locker thread stop
    mu_check(furi_thread_join(locker_thread));
    furi_thread_free(locker_thread);

    // clean data
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);

    mu_assert(result, "cannot open locked file");
}

MU_TEST(storage_file_open_close) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file;

    file = storage_file_alloc(storage);
    mu_check(storage_file_open(file, STORAGE_LOCKED_FILE, FSAM_READ_WRITE, FSOM_OPEN_EXISTING));
    storage_file_close(file);
    storage_file_free(file);

    for(size_t i = 0; i < 10; i++) {
        file = storage_file_alloc(storage);
        mu_check(
            storage_file_open(file, STORAGE_LOCKED_FILE, FSAM_READ_WRITE, FSOM_OPEN_EXISTING));
        storage_file_free(file);
    }

    furi_record_close(RECORD_STORAGE);
}

static bool storage_file_read_write_test(File* file, uint8_t* data, size_t test_size) {
    const char* filename = UNIT_TESTS_PATH("storage_chunk.test");

    // fill with pattern
    for(size_t i = 0; i < test_size; i++) {
        data[i] = (i % 113);
    }

    bool result = false;
    do {
        if(!storage_file_open(file, filename, FSAM_WRITE, FSOM_CREATE_ALWAYS)) break;
        if(test_size != storage_file_write(file, data, test_size)) break;
        storage_file_close(file);

        // reset data
        memset(data, 0, test_size);

        if(!storage_file_open(file, filename, FSAM_READ, FSOM_OPEN_EXISTING)) break;
        if(test_size != storage_file_read(file, data, test_size)) break;
        storage_file_close(file);

        // check that data is correct
        for(size_t i = 0; i < test_size; i++) {
            if(data[i] != (i % 113)) {
                break;
            }
        }

        result = true;
    } while(false);

    return result;
}

MU_TEST(storage_file_read_write_64k) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    size_t size_1k = 1024;
    size_t size_64k = size_1k + size_1k * 63;
    size_t size_65k = size_64k + size_1k;
    size_t size_max = size_65k + 8;

    size_t max_ram_block = memmgr_heap_get_max_free_block();

    if(max_ram_block < size_max) {
        mu_warn("Not enough RAM for >64k block test");
    } else {
        uint8_t* data = malloc(size_max);
        mu_check(storage_file_read_write_test(file, data, size_1k));
        mu_check(storage_file_read_write_test(file, data, size_64k));
        mu_check(storage_file_read_write_test(file, data, size_65k));
        mu_check(storage_file_read_write_test(file, data, size_max));
        free(data);
    }

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
}

MU_TEST_SUITE(storage_file) {
    storage_file_open_lock_setup();
    MU_RUN_TEST(storage_file_open_close);
    MU_RUN_TEST(storage_file_open_lock);
    storage_file_open_lock_teardown();
}

MU_TEST_SUITE(storage_file_64k) {
    MU_RUN_TEST(storage_file_read_write_64k);
}

MU_TEST(storage_dir_open_close) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file;

    file = storage_file_alloc(storage);
    mu_check(storage_dir_open(file, STORAGE_LOCKED_DIR));
    storage_dir_close(file);
    storage_file_free(file);

    for(size_t i = 0; i < 10; i++) {
        file = storage_file_alloc(storage);
        mu_check(storage_dir_open(file, STORAGE_LOCKED_DIR));
        storage_file_free(file);
    }

    furi_record_close(RECORD_STORAGE);
}

static int32_t storage_dir_locker(void* ctx) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    FuriSemaphore* semaphore = ctx;
    File* file = storage_file_alloc(storage);
    furi_check(storage_dir_open(file, STORAGE_LOCKED_DIR));
    furi_semaphore_release(semaphore);
    furi_delay_ms(100);

    furi_check(storage_dir_close(file));
    furi_record_close(RECORD_STORAGE);
    storage_file_free(file);
    return 0;
}

MU_TEST(storage_dir_open_lock) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    bool result = false;
    FuriSemaphore* semaphore = furi_semaphore_alloc(1, 0);
    File* file = storage_file_alloc(storage);

    // file_locker thread start
    FuriThread* locker_thread =
        furi_thread_alloc_ex("StorageDirLocker", 2048, storage_dir_locker, semaphore);
    furi_thread_start(locker_thread);

    // wait for dir lock
    furi_semaphore_acquire(semaphore, FuriWaitForever);
    furi_semaphore_free(semaphore);

    result = storage_dir_open(file, STORAGE_LOCKED_DIR);
    storage_dir_close(file);

    // file_locker thread stop
    mu_check(furi_thread_join(locker_thread));
    furi_thread_free(locker_thread);

    // clean data
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);

    mu_assert(result, "cannot open locked dir");
}

MU_TEST(storage_dir_exists_test) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    mu_check(!storage_dir_exists(storage, STORAGE_TEST_DIR));
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, STORAGE_TEST_DIR));
    mu_check(storage_dir_exists(storage, STORAGE_TEST_DIR));
    mu_assert_int_eq(FSE_OK, storage_common_remove(storage, STORAGE_TEST_DIR));

    furi_record_close(RECORD_STORAGE);
}

#define STORAGE_MTIME_FILE UNIT_TESTS_PATH("mtime.test")
#define STORAGE_MTIME_DIR  UNIT_TESTS_PATH("mtime_dir")

MU_TEST(storage_mtime) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkdir(storage, EXT_PATH(".tmp/unit_tests"));
    storage_simply_remove(storage, STORAGE_MTIME_FILE);
    storage_simply_remove(storage, STORAGE_MTIME_DIR);

    // FAT keeps 2 s steps, rounded down
    uint32_t before = furi_hal_rtc_get_timestamp() & ~1U;
    mu_assert(storage_file_create(storage, STORAGE_MTIME_FILE, "mtime"), "create file");
    mu_assert(storage_simply_mkdir(storage, STORAGE_MTIME_DIR), "create dir");
    uint32_t after = furi_hal_rtc_get_timestamp();

    FileInfo file_info = {0};
    mu_assert_int_eq(FSE_OK, storage_common_stat(storage, STORAGE_MTIME_FILE, &file_info));
    mu_assert(file_info.mtime >= before && file_info.mtime <= after, "file mtime");

    FileInfo dir_info = {0};
    mu_assert_int_eq(FSE_OK, storage_common_stat(storage, STORAGE_MTIME_DIR, &dir_info));
    mu_assert(dir_info.mtime >= before && dir_info.mtime <= after, "dir mtime");

    // A directory listing reports the same time as stat
    File* dir = storage_file_alloc(storage);
    mu_assert(storage_dir_open(dir, EXT_PATH(".tmp/unit_tests")), "open dir");
    FileInfo entry_info = {0};
    char name[32];
    bool found = false;
    while(!found && storage_dir_read(dir, &entry_info, name, sizeof(name))) {
        found = strcmp(name, "mtime.test") == 0;
    }
    storage_dir_close(dir);
    storage_file_free(dir);
    mu_assert(found, "file listed");
    mu_assert_int_eq(file_info.mtime, entry_info.mtime);

    // A missing file has no time
    FileInfo missing_info = {.mtime = UINT32_MAX};
    mu_assert_int_eq(
        FSE_NOT_EXIST,
        storage_common_stat(storage, UNIT_TESTS_PATH("mtime.missing"), &missing_info));
    mu_assert_int_eq(0, missing_info.mtime);

    storage_simply_remove(storage, STORAGE_MTIME_FILE);
    storage_simply_remove(storage, STORAGE_MTIME_DIR);
    furi_record_close(RECORD_STORAGE);
}

MU_TEST_SUITE(storage_dir) {
    MU_RUN_TEST(storage_dir_open_close);
    MU_RUN_TEST(storage_dir_open_lock);
    MU_RUN_TEST(storage_dir_exists_test);
    MU_RUN_TEST(storage_mtime);
}

static const char* const storage_copy_test_paths[] = {
    "1",
    "11",
    "111",
    "1/2",
    "1/22",
    "1/222",
    "11/1",
    "111/2",
    "111/22",
    "111/22/33",
};

static const char* const storage_copy_test_files[] = {
    "file.test",
    "1/file.test",
    "111/22/33/file.test",
};

static bool write_file_13DA(Storage* storage, const char* path) {
    File* file = storage_file_alloc(storage);
    bool result = false;
    if(storage_file_open(file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        result = storage_file_write(file, "13DA", 4) == 4;
    }
    storage_file_close(file);
    storage_file_free(file);

    return result;
}

static bool check_file_13DA(Storage* storage, const char* path) {
    File* file = storage_file_alloc(storage);
    bool result = false;
    if(storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING)) {
        char data[10] = {0};
        result = storage_file_read(file, data, 4) == 4;
        if(result) {
            result = memcmp(data, "13DA", 4) == 0;
        }
    }
    storage_file_close(file);
    storage_file_free(file);

    return result;
}

static void storage_dir_create(Storage* storage, const char* base) {
    FuriString* path;
    path = furi_string_alloc();

    storage_common_mkdir(storage, base);

    for(size_t i = 0; i < COUNT_OF(storage_copy_test_paths); i++) {
        furi_string_printf(path, "%s/%s", base, storage_copy_test_paths[i]);
        storage_common_mkdir(storage, furi_string_get_cstr(path));
    }

    for(size_t i = 0; i < COUNT_OF(storage_copy_test_files); i++) {
        furi_string_printf(path, "%s/%s", base, storage_copy_test_files[i]);
        write_file_13DA(storage, furi_string_get_cstr(path));
    }

    furi_string_free(path);
}

static void storage_dir_remove(Storage* storage, const char* base) {
    storage_simply_remove_recursive(storage, base);
}

static bool storage_dir_rename_check(Storage* storage, const char* base) {
    bool result = false;
    FuriString* path;
    path = furi_string_alloc();

    result = (storage_common_stat(storage, base, NULL) == FSE_OK);

    if(result) {
        for(size_t i = 0; i < COUNT_OF(storage_copy_test_paths); i++) {
            furi_string_printf(path, "%s/%s", base, storage_copy_test_paths[i]);
            result = (storage_common_stat(storage, furi_string_get_cstr(path), NULL) == FSE_OK);
            if(!result) {
                break;
            }
        }
    }

    if(result) {
        for(size_t i = 0; i < COUNT_OF(storage_copy_test_files); i++) {
            furi_string_printf(path, "%s/%s", base, storage_copy_test_files[i]);
            result = check_file_13DA(storage, furi_string_get_cstr(path));
            if(!result) {
                break;
            }
        }
    }

    furi_string_free(path);
    return result;
}

static bool storage_dir_has_exact_name(Storage* storage, const char* dir_path, const char* name) {
    bool result = false;
    File* file = storage_file_alloc(storage);

    if(storage_dir_open(file, dir_path)) {
        FileInfo fileinfo;
        char entry[256];
        while(storage_dir_read(file, &fileinfo, entry, sizeof(entry))) {
            if(strcmp(entry, name) == 0) {
                result = true;
                break;
            }
        }
        storage_dir_close(file);
    }

    storage_file_free(file);
    return result;
}

MU_TEST(storage_file_rename) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    mu_check(write_file_13DA(storage, UNIT_TESTS_PATH("file.old")));
    mu_check(check_file_13DA(storage, UNIT_TESTS_PATH("file.old")));
    mu_assert_int_eq(
        FSE_OK,
        storage_common_rename(storage, UNIT_TESTS_PATH("file.old"), UNIT_TESTS_PATH("file.new")));
    mu_assert_int_eq(
        FSE_NOT_EXIST, storage_common_stat(storage, UNIT_TESTS_PATH("file.old"), NULL));
    mu_assert_int_eq(FSE_OK, storage_common_stat(storage, UNIT_TESTS_PATH("file.new"), NULL));
    mu_check(check_file_13DA(storage, UNIT_TESTS_PATH("file.new")));
    mu_assert_int_eq(FSE_OK, storage_common_remove(storage, UNIT_TESTS_PATH("file.new")));
    // The Sub-GHz ignore list tells "no file" from an error
    mu_assert_int_eq(
        FSE_NOT_EXIST,
        storage_common_rename(storage, UNIT_TESTS_PATH("file.old"), UNIT_TESTS_PATH("file.new")));

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_file_rename_case_only) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    mu_check(write_file_13DA(storage, UNIT_TESTS_PATH("file.case")));

    if(storage_common_equivalent_path(
           storage, UNIT_TESTS_PATH("file.case"), UNIT_TESTS_PATH("FILE.CASE"))) {
        mu_assert_int_eq(
            FSE_OK,
            storage_common_rename(
                storage, UNIT_TESTS_PATH("file.case"), UNIT_TESTS_PATH("FILE.CASE")));
        mu_check(check_file_13DA(storage, UNIT_TESTS_PATH("FILE.CASE")));
        mu_check(storage_dir_has_exact_name(storage, EXT_PATH(".tmp/unit_tests"), "FILE.CASE"));
        mu_assert_int_eq(FSE_OK, storage_common_remove(storage, UNIT_TESTS_PATH("FILE.CASE")));
    } else {
        mu_assert_int_eq(FSE_OK, storage_common_remove(storage, UNIT_TESTS_PATH("file.case")));
    }

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_file_rename_same_entry) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const char* file = UNIT_TESTS_PATH("file.same");

    // Other spellings of the same path
    static const char* new_paths[] = {
        UNIT_TESTS_PATH("file.same"),
        UNIT_TESTS_PATH("file.same "),
        UNIT_TESTS_PATH("file.same."),
        UNIT_TESTS_PATH("/file.same"),
        UNIT_TESTS_PATH("file.same/"),
    };

    mu_check(write_file_13DA(storage, file));
    for(size_t i = 0; i < COUNT_OF(new_paths); i++) {
        mu_assert_int_eq(FSE_OK, storage_common_rename(storage, file, new_paths[i]));
        mu_check(check_file_13DA(storage, file));
    }
    mu_assert_int_eq(FSE_OK, storage_common_remove(storage, file));

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_file_rename_replace) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    const char* old_path = UNIT_TESTS_PATH("file.old");
    const char* new_path = UNIT_TESTS_PATH("file.new");
    const char* open_paths[] = {old_path, new_path, UNIT_TESTS_PATH("FILE.new")};
    FS_Error errors[COUNT_OF(open_paths)];

    mu_check(write_file_13DA(storage, old_path));
    mu_check(storage_file_create(storage, new_path, "replaced"));

    // Refused while one of them is open
    for(size_t i = 0; i < COUNT_OF(open_paths); i++) {
        storage_file_open(file, open_paths[i], FSAM_READ, FSOM_OPEN_EXISTING);
        errors[i] = storage_common_rename(storage, old_path, new_path);
        storage_file_close(file);
    }
    storage_file_free(file);
    for(size_t i = 0; i < COUNT_OF(open_paths); i++) {
        mu_assert_int_eq(FSE_ALREADY_OPEN, errors[i]);
    }
    mu_check(check_file_13DA(storage, old_path));
    mu_check(!check_file_13DA(storage, new_path));

    mu_assert_int_eq(FSE_OK, storage_common_rename(storage, old_path, new_path));
    mu_check(check_file_13DA(storage, new_path));
    mu_check(!storage_common_exists(storage, old_path));
    mu_assert_int_eq(FSE_OK, storage_common_remove(storage, new_path));

    furi_record_close(RECORD_STORAGE);
}

static const char* dir_rename_tests[][2] = {
    {UNIT_TESTS_PATH("dir.old"), UNIT_TESTS_PATH("dir.new")},
    {UNIT_TESTS_PATH("test_dir"), UNIT_TESTS_PATH("test_dir-new")},
    {UNIT_TESTS_PATH("test"), UNIT_TESTS_PATH("test-test")},
};

MU_TEST(storage_dir_rename) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    for(size_t i = 0; i < COUNT_OF(dir_rename_tests); i++) {
        const char* old_path = dir_rename_tests[i][0];
        const char* new_path = dir_rename_tests[i][1];

        storage_dir_create(storage, old_path);
        mu_check(storage_dir_rename_check(storage, old_path));

        mu_assert_int_eq(FSE_OK, storage_common_rename(storage, old_path, new_path));
        mu_assert_int_eq(FSE_NOT_EXIST, storage_common_stat(storage, old_path, NULL));
        mu_check(storage_dir_rename_check(storage, new_path));

        storage_dir_remove(storage, new_path);
        mu_assert_int_eq(FSE_NOT_EXIST, storage_common_stat(storage, new_path, NULL));
    }

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_copy_to_itself) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const char* dir = UNIT_TESTS_PATH("dir.self");
    const char* file = UNIT_TESTS_PATH("dir.self/file");
    const char* nested = UNIT_TESTS_PATH("dir.self/copy");

    storage_simply_remove_recursive(storage, dir);
    mu_check(storage_simply_mkdir(storage, dir));
    mu_check(write_file_13DA(storage, file));

    mu_assert_int_eq(FSE_INVALID_NAME, storage_common_copy(storage, file, file));
    mu_assert_int_eq(FSE_INVALID_NAME, storage_common_copy(storage, dir, dir));
    mu_assert_int_eq(FSE_INVALID_NAME, storage_common_copy(storage, dir, nested));
    mu_assert_int_eq(FSE_INVALID_NAME, storage_common_rename(storage, dir, nested));
    mu_check(!storage_common_exists(storage, nested));
    mu_check(check_file_13DA(storage, file));

    mu_check(storage_simply_remove_recursive(storage, dir));
    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_remove_recursive_open_file) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    const char* dir = UNIT_TESTS_PATH("dir.open");

    mu_check(storage_simply_mkdir(storage, dir));
    mu_check(storage_simply_mkdir(storage, UNIT_TESTS_PATH("dir.open/sub")));
    mu_check(storage_file_open(
        file, UNIT_TESTS_PATH("dir.open/sub/file"), FSAM_WRITE, FSOM_CREATE_ALWAYS));

    const bool removed = storage_simply_remove_recursive(storage, dir);
    const bool kept = storage_file_exists(storage, UNIT_TESTS_PATH("dir.open/sub/file"));
    storage_file_free(file);
    mu_check(!removed);
    mu_check(kept);

    mu_check(storage_simply_remove_recursive(storage, dir));
    mu_check(!storage_common_exists(storage, dir));

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_dir_rename_refused) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const char* dir = UNIT_TESTS_PATH("dir.refused");
    const char* other = UNIT_TESTS_PATH("file.other");

    // The filesystem ignores the dot and takes the backslash for a slash
    static const char* inside[] = {
        UNIT_TESTS_PATH("dir.refused/new"),
        UNIT_TESTS_PATH("DIR.refused./1/new"),
        UNIT_TESTS_PATH("dir.refused\\new"),
    };

    storage_simply_remove_recursive(storage, dir);
    storage_simply_remove_recursive(storage, other);
    storage_dir_create(storage, dir);
    mu_check(write_file_13DA(storage, other));

    for(size_t i = 0; i < COUNT_OF(inside); i++) {
        mu_assert_int_eq(FSE_INVALID_NAME, storage_common_rename(storage, dir, inside[i]));
    }
    mu_assert_int_eq(FSE_EXIST, storage_common_rename(storage, dir, other));

    File* file = storage_file_alloc(storage);
    storage_file_open(
        file, UNIT_TESTS_PATH("dir.refused/1/file.test"), FSAM_READ, FSOM_OPEN_EXISTING);
    const FS_Error error = storage_common_rename(storage, dir, UNIT_TESTS_PATH("dir.new"));
    storage_file_free(file);
    mu_assert_int_eq(FSE_ALREADY_OPEN, error);

    mu_check(storage_dir_rename_check(storage, dir));
    mu_check(check_file_13DA(storage, other));
    mu_check(storage_simply_remove_recursive(storage, dir));
    mu_assert_int_eq(FSE_OK, storage_common_remove(storage, other));

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_dir_copy_and_move) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const char* dir = UNIT_TESTS_PATH("dir.source");
    const char* copy = UNIT_TESTS_PATH("dir.copy");
    const char* moved = UNIT_TESTS_PATH("dir.copy/1/moved");

    storage_simply_remove_recursive(storage, dir);
    storage_simply_remove_recursive(storage, copy);
    storage_dir_create(storage, dir);

    mu_assert_int_eq(FSE_OK, storage_common_copy(storage, dir, copy));
    mu_check(storage_dir_rename_check(storage, dir));
    mu_check(storage_dir_rename_check(storage, copy));

    mu_assert_int_eq(FSE_OK, storage_common_rename(storage, dir, moved));
    mu_check(!storage_common_exists(storage, dir));
    mu_check(storage_dir_rename_check(storage, moved));
    mu_check(storage_simply_remove_recursive(storage, copy));

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(storage_equiv_and_subdir) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    mu_assert_int_eq(
        true,
        storage_common_equivalent_path(storage, UNIT_TESTS_PATH("blah"), UNIT_TESTS_PATH("blah")));
    mu_assert_int_eq(
        true,
        storage_common_equivalent_path(
            storage, UNIT_TESTS_PATH("blah/"), UNIT_TESTS_PATH("blah/")));
    mu_assert_int_eq(
        false,
        storage_common_equivalent_path(
            storage, UNIT_TESTS_PATH("blah"), UNIT_TESTS_PATH("blah-blah")));
    mu_assert_int_eq(
        false,
        storage_common_equivalent_path(
            storage, UNIT_TESTS_PATH("blah/"), UNIT_TESTS_PATH("blah-blah/")));

    mu_assert_int_eq(
        true, storage_common_is_subdir(storage, UNIT_TESTS_PATH("blah"), UNIT_TESTS_PATH("blah")));
    mu_assert_int_eq(
        true,
        storage_common_is_subdir(storage, UNIT_TESTS_PATH("blah"), UNIT_TESTS_PATH("blah/blah")));
    mu_assert_int_eq(
        false,
        storage_common_is_subdir(storage, UNIT_TESTS_PATH("blah/blah"), UNIT_TESTS_PATH("blah")));
    mu_assert_int_eq(
        false,
        storage_common_is_subdir(storage, UNIT_TESTS_PATH("blah"), UNIT_TESTS_PATH("blah-blah")));

    furi_record_close(RECORD_STORAGE);
}

MU_TEST_SUITE(storage_rename) {
    MU_RUN_TEST(storage_file_rename);
    MU_RUN_TEST(storage_file_rename_case_only);
    MU_RUN_TEST(storage_file_rename_same_entry);
    MU_RUN_TEST(storage_file_rename_replace);
    MU_RUN_TEST(storage_dir_rename);
    MU_RUN_TEST(storage_copy_to_itself);
    MU_RUN_TEST(storage_remove_recursive_open_file);
    MU_RUN_TEST(storage_dir_rename_refused);
    MU_RUN_TEST(storage_dir_copy_and_move);
    MU_RUN_TEST(storage_equiv_and_subdir);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    for(size_t i = 0; i < COUNT_OF(dir_rename_tests); i++) {
        storage_dir_remove(storage, dir_rename_tests[i][0]);
        storage_dir_remove(storage, dir_rename_tests[i][1]);
    }
    furi_record_close(RECORD_STORAGE);
}

#define APPSDATA_APP_PATH(path) APPS_DATA_PATH "/" path

static const char* storage_test_apps[] = {
    "-_twilight_-",
    "-_rainbow_-",
    "-_pinkie_-",
    "-_apple_-",
    "-_flutter_-",
    "-_rare_-",
};

static size_t storage_test_apps_count = COUNT_OF(storage_test_apps);

static int32_t storage_test_app(void* arg) {
    UNUSED(arg);
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_common_remove(storage, "/data/test");
    int32_t ret = storage_file_create(storage, "/data/test", "test");
    furi_record_close(RECORD_STORAGE);
    return ret;
}

MU_TEST(test_storage_data_path_apps) {
    for(size_t i = 0; i < storage_test_apps_count; i++) {
        FuriThread* thread =
            furi_thread_alloc_ex(storage_test_apps[i], 1024, storage_test_app, NULL);
        furi_thread_set_appid(thread, storage_test_apps[i]);
        furi_thread_start(thread);
        furi_thread_join(thread);

        mu_assert_int_eq(true, furi_thread_get_return_code(thread));

        // Check if app data dir and file exists
        Storage* storage = furi_record_open(RECORD_STORAGE);
        FuriString* expected = furi_string_alloc();
        furi_string_printf(expected, APPSDATA_APP_PATH("%s"), storage_test_apps[i]);

        mu_check(storage_dir_exists(storage, furi_string_get_cstr(expected)));
        furi_string_cat(expected, "/test");
        mu_check(storage_file_exists(storage, furi_string_get_cstr(expected)));

        furi_string_printf(expected, APPSDATA_APP_PATH("%s"), storage_test_apps[i]);
        storage_simply_remove_recursive(storage, furi_string_get_cstr(expected));

        furi_record_close(RECORD_STORAGE);

        furi_string_free(expected);
        furi_thread_free(thread);
    }
}

MU_TEST(test_storage_data_path) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    File* file = storage_file_alloc(storage);
    mu_check(storage_dir_open(file, "/data"));
    mu_check(storage_dir_close(file));
    storage_file_free(file);

    // check that appsdata folder exists
    mu_check(storage_dir_exists(storage, APPS_DATA_PATH));

    furi_record_close(RECORD_STORAGE);
}

MU_TEST(test_storage_common_migrate) {
    Storage* storage = furi_record_open(RECORD_STORAGE);

    // Setup test folders
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));

    // Test migration from non existing
    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    // Test migration from existing folder to non existing
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, UNIT_TESTS_PATH("migrate_old")));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old/file1"), "test1"));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old/file2.ext"), "test2"));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old/file3.ext.ext"), "test3"));
    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file1")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file2.ext")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file3.ext.ext")));
    mu_check(storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_old")));

    // Test migration from existing folder to existing folder
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, UNIT_TESTS_PATH("migrate_old")));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old/file1"), "test1"));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old/file2.ext"), "test2"));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old/file3.ext.ext"), "test3"));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file1")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file2.ext")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file3.ext.ext")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file11")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file21.ext")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new/file3.ext1.ext")));
    mu_check(storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_old")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));

    // Test migration from empty folder to existing file
    // Expected result: FSE_OK, folder removed, file untouched
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, UNIT_TESTS_PATH("migrate_old")));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_new"), "test1"));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_old")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));

    // Test migration from empty folder to existing folder
    // Expected result: FSE_OK, old folder removed, new folder untouched
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, UNIT_TESTS_PATH("migrate_old")));
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, UNIT_TESTS_PATH("migrate_new")));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_old")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));

    // Test migration from existing file to non existing, no extension
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old"), "test1"));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_file_exists(storage, UNIT_TESTS_PATH("migrate_old")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));

    // Test migration from existing file to non existing, with extension
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old.file"), "test1"));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old.file"), UNIT_TESTS_PATH("migrate_new.file")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new.file")));
    mu_check(!storage_file_exists(storage, UNIT_TESTS_PATH("migrate_old.file")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old.file"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new.file"));

    // Test migration from existing file to existing file, no extension
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old"), "test1"));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_new"), "test2"));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_file_exists(storage, UNIT_TESTS_PATH("migrate_old")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new1")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new1"));

    // Test migration from existing file to existing file, with extension
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old.file"), "test1"));
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_new.file"), "test2"));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old.file"), UNIT_TESTS_PATH("migrate_new.file")));

    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new.file")));
    mu_check(!storage_file_exists(storage, UNIT_TESTS_PATH("migrate_old.file")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new1.file")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old.file"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new.file"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new1.file"));

    // Test migration from existing file to existing folder
    mu_check(storage_file_create(storage, UNIT_TESTS_PATH("migrate_old"), "test1"));
    mu_assert_int_eq(FSE_OK, storage_common_mkdir(storage, UNIT_TESTS_PATH("migrate_new")));

    mu_assert_int_eq(
        FSE_OK,
        storage_common_migrate(
            storage, UNIT_TESTS_PATH("migrate_old"), UNIT_TESTS_PATH("migrate_new")));

    mu_check(storage_dir_exists(storage, UNIT_TESTS_PATH("migrate_new")));
    mu_check(!storage_file_exists(storage, UNIT_TESTS_PATH("migrate_old")));
    mu_check(storage_file_exists(storage, UNIT_TESTS_PATH("migrate_new1")));

    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_old"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new"));
    storage_simply_remove_recursive(storage, UNIT_TESTS_PATH("migrate_new1"));

    furi_record_close(RECORD_STORAGE);
}

#define MD5_HASH_SIZE (16)
#include <lib/toolbox/md5_calc.h>

MU_TEST(test_md5_calc) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    const char* path = UNIT_TESTS_RESOURCES_PATH("storage/md5.txt");
    const char* md5_cstr = "2a456fa43e75088fdde41c93159d62a2";
    const uint8_t md5[MD5_HASH_SIZE] = {
        0x2a,
        0x45,
        0x6f,
        0xa4,
        0x3e,
        0x75,
        0x08,
        0x8f,
        0xdd,
        0xe4,
        0x1c,
        0x93,
        0x15,
        0x9d,
        0x62,
        0xa2,
    };

    uint8_t md5_output[MD5_HASH_SIZE];
    FuriString* md5_output_str = furi_string_alloc();
    memset(md5_output, 0, MD5_HASH_SIZE);

    mu_check(md5_calc_file(file, path, md5_output, NULL));
    mu_check(md5_string_calc_file(file, path, md5_output_str, NULL));

    mu_assert_mem_eq(md5, md5_output, MD5_HASH_SIZE);
    mu_assert_string_eq(md5_cstr, furi_string_get_cstr(md5_output_str));

    storage_file_free(file);
    furi_string_free(md5_output_str);
    furi_record_close(RECORD_STORAGE);
}

MU_TEST_SUITE(test_data_path) {
    MU_RUN_TEST(test_storage_data_path);
    MU_RUN_TEST(test_storage_data_path_apps);
}

MU_TEST_SUITE(test_storage_common) {
    MU_RUN_TEST(test_storage_common_migrate);
}

MU_TEST_SUITE(test_md5_calc_suite) {
    MU_RUN_TEST(test_md5_calc);
}

int run_minunit_test_storage(void) {
    MU_RUN_SUITE(storage_file);
    MU_RUN_SUITE(storage_file_64k);
    MU_RUN_SUITE(storage_dir);
    MU_RUN_SUITE(storage_rename);
    MU_RUN_SUITE(test_data_path);
    MU_RUN_SUITE(test_storage_common);
    MU_RUN_SUITE(test_md5_calc_suite);
    return MU_EXIT_CODE;
}

TEST_API_DEFINE(run_minunit_test_storage)
