#include "bt_settings.h"
#include "bt_settings_filename.h"

#include <furi.h>

#include <flipper_format/flipper_format.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define TAG "BtSettings"

#define BT_SETTINGS_PATH    INT_PATH(BT_SETTINGS_FILE_NAME)
#define BT_SETTINGS_VERSION (0)
#define BT_SETTINGS_MAGIC   (0x19)

static bool bt_settings_load_text(BtSettings* bt_settings) {
    bool success = false;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    FlipperFormat* file = flipper_format_file_alloc(storage);

    do {
        if(!flipper_format_file_open_existing(file, BT_SETTINGS_PATH)) break;
        if(!flipper_format_read_bool(file, "Enabled", &bt_settings->enabled, 1)) break;
        success = true;
    } while(false);

    flipper_format_free(file);
    furi_record_close(RECORD_STORAGE);
    return success;
}

static bool bt_settings_load_binary(BtSettings* bt_settings) {
    return saved_struct_load(
        BT_SETTINGS_PATH, bt_settings, sizeof(BtSettings), BT_SETTINGS_MAGIC, BT_SETTINGS_VERSION);
}

void bt_settings_load(BtSettings* bt_settings) {
    furi_assert(bt_settings);

    bool load_success = bt_settings_load_text(bt_settings);

    if(!load_success && bt_settings_load_binary(bt_settings)) {
        load_success = true;
        bt_settings_save(bt_settings);
    }

    if(!load_success) {
        FURI_LOG_W(TAG, "Failed to load settings, using defaults");

        bt_settings->enabled = false;
        bt_settings_save(bt_settings);
    }
}

void bt_settings_save(const BtSettings* bt_settings) {
    furi_assert(bt_settings);

    const bool success = saved_struct_save(
        BT_SETTINGS_PATH, bt_settings, sizeof(BtSettings), BT_SETTINGS_MAGIC, BT_SETTINGS_VERSION);

    if(!success) {
        FURI_LOG_E(TAG, "Failed to save settings");
    }
}
