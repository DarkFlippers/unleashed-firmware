#include "ibutton_settings.h"

#include <furi.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define TAG "IButtonSettings"

// Private to this file: the app, the CLI and third-party apps go through the accessors, so the
// stored layout is free to change. Bump the version whenever it does, and keep reading every
// older version as below, or the bump drops the user's choices. Appending a write target needs no
// bump: a file decides only the targets it knew, the rest take their default.
#define IBUTTON_SETTINGS_FOLDER  EXT_PATH("ibutton")
#define IBUTTON_SETTINGS_PATH    IBUTTON_SETTINGS_FOLDER "/.ibutton.settings"
#define IBUTTON_SETTINGS_VERSION (2)
#define IBUTTON_SETTINGS_MAGIC   (0x1B)

// Version 1 stored the enabled mask alone, written by firmware that knew the targets before
// Arctic Bear.
#define IBUTTON_SETTINGS_V1_VERSION (1)
#define IBUTTON_SETTINGS_V1_KNOWN   (IBUTTON_WRITE_TARGET_BIT(iButtonWriteTargetArcticBear) - 1)

typedef struct {
    iButtonWriteTargetMask enabled;
    iButtonWriteTargetMask known;
} iButtonSettings;

// The setter below builds the whole struct, so a field it does not set would be zeroed by it.
_Static_assert(
    sizeof(iButtonSettings) == 2 * sizeof(iButtonWriteTargetMask),
    "Adding a setting: make ibutton_settings_set_write_targets() load before it stores");

iButtonWriteTargetMask ibutton_settings_get_write_targets(void) {
    // Stat before loading, not after: no file is the normal state until the user changes
    // something, and saved_struct_load() logs a missing file at E.
    Storage* storage = furi_record_open(RECORD_STORAGE);
    FS_Error stat = storage_common_stat(storage, IBUTTON_SETTINGS_PATH, NULL);
    furi_record_close(RECORD_STORAGE);

    if(stat == FSE_OK) {
        // Header first: a load with the wrong version would log the mismatch at E.
        uint8_t version = 0;
        const bool header = saved_struct_get_metadata(IBUTTON_SETTINGS_PATH, NULL, &version, NULL);

        iButtonSettings settings;
        bool loaded = false;
        if(version == IBUTTON_SETTINGS_VERSION) {
            loaded = saved_struct_load(
                IBUTTON_SETTINGS_PATH,
                &settings,
                sizeof(settings),
                IBUTTON_SETTINGS_MAGIC,
                IBUTTON_SETTINGS_VERSION);
        } else if(version == IBUTTON_SETTINGS_V1_VERSION) {
            settings.known = IBUTTON_SETTINGS_V1_KNOWN;
            loaded = saved_struct_load(
                IBUTTON_SETTINGS_PATH,
                &settings.enabled,
                sizeof(settings.enabled),
                IBUTTON_SETTINGS_MAGIC,
                IBUTTON_SETTINGS_V1_VERSION);
        }

        if(loaded) {
            // Masked: a file from a newer firmware can know targets this build does not
            const iButtonWriteTargetMask known = settings.known & IBUTTON_WRITE_TARGET_MASK_ALL;
            return (settings.enabled & known) | (ibutton_write_targets_default() & ~known);
        }

        // Left in place: a version this build cannot read may be one a newer firmware can.
        if(header) {
            FURI_LOG_W(
                TAG,
                "%s version %u unusable, using the default write targets",
                IBUTTON_SETTINGS_PATH,
                version);
        } else {
            FURI_LOG_W(
                TAG,
                "%s header unreadable, using the default write targets",
                IBUTTON_SETTINGS_PATH);
        }

    } else if(stat != FSE_NOT_EXIST) {
        FURI_LOG_W(
            TAG,
            "%s unreachable (%s), using the default write targets",
            IBUTTON_SETTINGS_PATH,
            storage_error_get_desc(stat));
    }

    return ibutton_write_targets_default();
}

bool ibutton_settings_set_write_targets(iButtonWriteTargetMask mask) {
    iButtonSettings settings = {
        .enabled = mask & IBUTTON_WRITE_TARGET_MASK_ALL,
        .known = IBUTTON_WRITE_TARGET_MASK_ALL,
    };

    // Defensive: the app normally creates this folder on startup, but the user can delete it.
    // Return deliberately unchecked - the save below fails and reports if this did not work.
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkdir(storage, IBUTTON_SETTINGS_FOLDER);
    furi_record_close(RECORD_STORAGE);

    bool result = saved_struct_save(
        IBUTTON_SETTINGS_PATH,
        &settings,
        sizeof(iButtonSettings),
        IBUTTON_SETTINGS_MAGIC,
        IBUTTON_SETTINGS_VERSION);

    if(!result) {
        FURI_LOG_E(TAG, "Failed to save %s", IBUTTON_SETTINGS_PATH);
    }

    return result;
}
