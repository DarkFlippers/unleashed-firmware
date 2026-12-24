#include "../remote_analyzer_i.h"

#include <dolphin/dolphin.h>
#include <gui/modules/validators.h>
#include <lib/flipper_format/flipper_format_i.h>
#include <lib/toolbox/name_generator.h>
#include <lib/toolbox/stream/stream.h>
#include <string.h>

static void ra_scene_save_name_text_input_callback(void* context) {
    furi_assert(context);
    RemoteAnalyzer* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, RaCustomEventSaveName);
}

static bool ra_scene_save_name_write_file(RemoteAnalyzer* app, const char* file_path) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    Stream* stream = flipper_format_get_raw_stream(app->signal_fff);
    bool saved = false;
    bool dialog_shown = false;

    do {
        // Match subghz_save_protocol_to_file 1:1
        flipper_format_rewind(app->signal_fff);
        flipper_format_delete_key(app->signal_fff, "Repeat");

        if(!storage_simply_mkdir(storage, EXT_PATH("subghz")) ||
           !storage_simply_mkdir(storage, RA_SAVE_FOLDER)) {
            dialog_message_show_storage_error(app->dialogs, "Cannot create\nfolder");
            dialog_shown = true;
            break;
        }

        if(!storage_simply_remove(storage, file_path)) {
            break;
        }

        stream_seek(stream, 0, StreamOffsetFromStart);
        stream_save_to_file(stream, storage, file_path, FSOM_CREATE_ALWAYS);

        if(storage_common_stat(storage, file_path, NULL) != FSE_OK) {
            break;
        }

        saved = true;
    } while(false);

    furi_record_close(RECORD_STORAGE);

    if(!saved && !dialog_shown) {
        dialog_message_show_storage_error(app->dialogs, "Cannot save\nkey file");
    }

    return saved;
}

void ra_scene_save_name_on_enter(void* context) {
    RemoteAnalyzer* app = context;

    char prefix[RA_MAX_LEN_NAME] = {0};
    DateTime datetime = {0};

    furi_mutex_acquire(app->signal_mutex, FuriWaitForever);
    strlcpy(prefix, furi_string_get_cstr(app->signal_protocol), sizeof(prefix));
    datetime = app->signal_datetime;
    furi_mutex_release(app->signal_mutex);

    // Replace path separators in protocol names (e.g. "iDo 117/111", "Telcoma/Cardin EDGE")
    for(size_t i = 0; prefix[i]; i++) {
        if(prefix[i] == '/') prefix[i] = '_';
    }

    name_generator_make_auto_datetime(
        app->save_name, sizeof(app->save_name), prefix[0] ? prefix : NULL, &datetime);

    text_input_set_header_text(app->text_input, "Name signal");
    text_input_set_minimum_length(app->text_input, 1);
    text_input_set_result_callback(
        app->text_input,
        ra_scene_save_name_text_input_callback,
        app,
        app->save_name,
        sizeof(app->save_name),
        true);

    ValidatorIsFile* validator = validator_is_file_alloc_init(RA_SAVE_FOLDER, RA_SAVE_EXT, "");
    text_input_set_validator(app->text_input, validator_is_file_callback, validator);

    view_dispatcher_switch_to_view(app->view_dispatcher, RaViewIdTextInput);
}

bool ra_scene_save_name_on_event(void* context, SceneManagerEvent event) {
    RemoteAnalyzer* app = context;

    if(event.type != SceneManagerEventTypeCustom) return false;
    if(event.event != RaCustomEventSaveName) return false;
    if(app->save_name[0] == '\0') return true;

    FuriString* file_path =
        furi_string_alloc_printf("%s/%s%s", RA_SAVE_FOLDER, app->save_name, RA_SAVE_EXT);
    const bool saved = ra_scene_save_name_write_file(app, furi_string_get_cstr(file_path));
    furi_string_free(file_path);

    if(saved) {
        dolphin_deed(DolphinDeedSubGhzSave);
        scene_manager_next_scene(app->scene_manager, RaSceneSaveSuccess);
    }

    return true;
}

void ra_scene_save_name_on_exit(void* context) {
    RemoteAnalyzer* app = context;

    void* validator_ctx = text_input_get_validator_callback_context(app->text_input);
    text_input_set_validator(app->text_input, NULL, NULL);
    if(validator_ctx) validator_is_file_free(validator_ctx);

    text_input_reset(app->text_input);
}
