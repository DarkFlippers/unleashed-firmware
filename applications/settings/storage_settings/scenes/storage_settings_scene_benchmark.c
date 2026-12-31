#include "../storage_settings.h"
#include <furi_hal.h>

#define BENCH_FILE       EXT_PATH("rwfiletest.bin")
#define BENCH_BLOCK_SIZE (16 * 1024)
// Only the 16 KB size uses multi-block writes, it needs enough of them to judge the card
#define BENCH_CHECK_SIZE (4 * 1024 * 1024)

static void
    storage_settings_scene_benchmark_dialog_callback(DialogExResult result, void* context) {
    StorageSettings* app = context;

    view_dispatcher_send_custom_event(app->view_dispatcher, result);
}

// One pass over the file, the read pass also compares the data with what was written
static bool storage_settings_scene_bench_pass(
    Storage* api,
    uint32_t* block,
    size_t size,
    uint32_t seed,
    bool write,
    uint32_t* speed) {
    const uint32_t total = size == BENCH_BLOCK_SIZE ? BENCH_CHECK_SIZE : BENCH_BLOCK_SIZE;
    uint8_t* data = (uint8_t*)block;
    uint32_t ticks = 0;

    File* file = storage_file_alloc(api);
    bool success = storage_file_open(
        file,
        BENCH_FILE,
        write ? FSAM_WRITE : FSAM_READ,
        write ? FSOM_CREATE_ALWAYS : FSOM_OPEN_EXISTING);

    for(uint32_t pos = 0; pos < total && success; pos += BENCH_BLOCK_SIZE) {
        // Cleared before a read: the block may still hold the data of the write pass
        for(size_t i = 0; i < BENCH_BLOCK_SIZE / sizeof(uint32_t); i++) {
            block[i] = write ? seed + pos + i : 0;
        }

        const uint32_t start = furi_get_tick();
        for(size_t i = 0; i < BENCH_BLOCK_SIZE && success; i += size) {
            success = (write ? storage_file_write(file, data + i, size) :
                               storage_file_read(file, data + i, size)) == size;
        }
        ticks += furi_get_tick() - start;

        for(size_t i = 0; i < BENCH_BLOCK_SIZE / sizeof(uint32_t); i++) {
            if(block[i] != seed + pos + i) success = false;
        }
    }

    success = storage_file_close(file) && success;
    storage_file_free(file);

    *speed = total / 1024 * furi_kernel_get_tick_frequency() / MAX(ticks, 1UL);
    return success;
}

static void storage_settings_scene_benchmark_show(StorageSettings* app) {
    dialog_ex_set_text(
        app->dialog_ex, furi_string_get_cstr(app->text_string), 0, 32, AlignLeft, AlignCenter);
}

static void storage_settings_scene_benchmark(StorageSettings* app) {
    static const uint16_t bench_size[] = {1, 32, 256, 512, 1024, BENCH_BLOCK_SIZE};
    FuriString* text = app->text_string;
    uint32_t* block = malloc(BENCH_BLOCK_SIZE);
    bool success = true;

    for(size_t i = 0; i < COUNT_OF(bench_size) && success; i++) {
        const uint16_t size = bench_size[i];
        // A new seed each time, so data left by an earlier file cannot pass the check
        const uint32_t seed = furi_hal_random_get();
        uint32_t speed;

        furi_string_cat_printf(text, "%s%ub: ", i ? "\n" : "", size);
        storage_settings_scene_benchmark_show(app);
        success = storage_settings_scene_bench_pass(app->fs_api, block, size, seed, true, &speed);

        if(success) {
            furi_string_cat_printf(text, "W %luK ", speed);
            storage_settings_scene_benchmark_show(app);

            success =
                storage_settings_scene_bench_pass(app->fs_api, block, size, seed, false, &speed);
            if(!success) {
                furi_string_cat(text, "Data error");
            } else if(size == BENCH_BLOCK_SIZE && !furi_hal_sd_is_multi_write_enabled()) {
                furi_string_cat(text, "Slow mode");
            } else {
                furi_string_cat_printf(
                    text, "R %luK%s", speed, size == BENCH_BLOCK_SIZE ? " OK" : "");
            }
        } else {
            // A full card is not a bad one
            uint64_t free_space;
            const bool full =
                storage_common_fs_info(app->fs_api, STORAGE_EXT_PATH_PREFIX, NULL, &free_space) ==
                    FSE_OK &&
                free_space == 0;
            furi_string_cat(text, full ? "No space" : "Write error");
        }

        storage_common_remove(app->fs_api, BENCH_FILE);
    }

    storage_settings_scene_benchmark_show(app);
    notification_message(app->notification, success ? &sequence_success : &sequence_error);

    free(block);
}

void storage_settings_scene_benchmark_on_enter(void* context) {
    StorageSettings* app = context;
    DialogEx* dialog_ex = app->dialog_ex;

    FS_Error sd_status = storage_sd_status(app->fs_api);
    scene_manager_set_scene_state(app->scene_manager, StorageSettingsBenchmark, sd_status);

    dialog_ex_set_context(dialog_ex, app);
    dialog_ex_set_result_callback(dialog_ex, storage_settings_scene_benchmark_dialog_callback);
    view_dispatcher_switch_to_view(app->view_dispatcher, StorageSettingsViewDialogEx);

    if(sd_status != FSE_OK) {
        dialog_ex_set_icon(dialog_ex, 83, 22, &I_WarningDolphinFlip_45x42);
        dialog_ex_set_header(dialog_ex, "SD Card Not Mounted", 64, 3, AlignCenter, AlignTop);
        dialog_ex_set_text(
            dialog_ex, "Try to reinsert\nor format SD\ncard.", 3, 19, AlignLeft, AlignTop);
        dialog_ex_set_center_button_text(dialog_ex, "Ok");
    } else {
        storage_settings_scene_benchmark(app);
    }
}

bool storage_settings_scene_benchmark_on_event(void* context, SceneManagerEvent event) {
    StorageSettings* app = context;
    bool consumed = false;

    FS_Error sd_status =
        scene_manager_get_scene_state(app->scene_manager, StorageSettingsBenchmark);

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case DialogExResultCenter:
            if(app->from_favorites) {
                scene_manager_stop(app->scene_manager);
                view_dispatcher_stop(app->view_dispatcher);
                return true;
            } else {
                consumed = scene_manager_search_and_switch_to_previous_scene(
                    app->scene_manager, StorageSettingsStart);
            }
            break;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        if(sd_status == FSE_OK) {
            if(app->from_favorites) {
                scene_manager_stop(app->scene_manager);
                view_dispatcher_stop(app->view_dispatcher);
                return true;
            } else {
                consumed = scene_manager_search_and_switch_to_previous_scene(
                    app->scene_manager, StorageSettingsStart);
            }
        } else {
            consumed = true;
        }
    }

    return consumed;
}

void storage_settings_scene_benchmark_on_exit(void* context) {
    StorageSettings* app = context;
    DialogEx* dialog_ex = app->dialog_ex;

    dialog_ex_reset(dialog_ex);

    furi_string_reset(app->text_string);
}
