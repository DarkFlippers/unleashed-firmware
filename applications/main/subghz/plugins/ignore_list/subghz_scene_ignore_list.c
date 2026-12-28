#include <ctype.h>
#include <subghz/subghz_i.h>
#include <gui/elements.h>
#include <lib/subghz/subghz_protocol_registry.h>
#include <storage/storage.h>

#define TAG "SubGhzIgnoreList"

// The loader needs every section in one piece, with 1 KB to spare. A full Read with "Delete old
// signals" on can leave only about 3.6 KB, so a part of the code has its own section
#define SECOND_SECTION __attribute__((section(".code2"), noinline))

#define TMP_PATH      SUBGHZ_IGNORE_LIST_PATH ".tmp"
// Growing a text needs the old and the new buffer, and a full Read has little to spare. The
// limit is also in subghz_ignore_list.h, and in the guide as "about 50 names"
#define KEPT_SIZE_MAX 512

#define ROW_HEIGHT     12
#define ROWS_ON_SCREEN 4
// Four rows leave 4 px above the buttons: the line below the actions takes 3, one stays blank
#define LINE_HEIGHT    3

// The first two rows change every protocol at once
#define ROW_LISTEN_ALL 0
#define ROW_IGNORE_ALL 1
#define ROW_FIRST      2
#define ROW_NONE       0xFF

typedef enum {
    RowListened,
    RowIgnored,
    RowMarked, // With OK. Turns the switch on: a mark that does nothing would look like a bug
} RowState;

typedef struct {
    const SubGhzProtocol* protocol;
    RowState state;
    RowState undo;
} Row;

typedef struct {
    Row* rows;
    uint8_t count;
    uint8_t first_listened; // Rows are not sorted again while the list is open
    uint8_t cursor;
    uint8_t top;

    uint8_t undo_row; // The action row that can be undone, or ROW_NONE
    bool changed;
} Model;

static View* view = NULL;

// Names in the file that this firmware does not know. Saving the list keeps them
static FuriString* unknown_names = NULL;

// "iDo 117/111" starts with a small letter
static char row_letter(const Model* model, uint8_t row) {
    return toupper((int)model->rows[row].protocol->name[0]);
}

static bool row_starts_section(const Model* model, uint8_t row) {
    return (row == 0) || (row == ROW_FIRST) || (row == model->first_listened) ||
           ((row > ROW_FIRST) && (row_letter(model, row) != row_letter(model, row - 1)));
}

static uint8_t section_next(const Model* model) {
    uint8_t row = model->cursor;
    do {
        row = (row + 1) % model->count;
    } while(!row_starts_section(model, row));
    return row;
}

static uint8_t section_previous(const Model* model) {
    uint8_t row = model->cursor;
    while(!row_starts_section(model, row)) {
        row--;
    }
    do {
        row = (row + model->count - 1) % model->count;
    } while(!row_starts_section(model, row));
    return row;
}

static void draw_section_button(
    Canvas* canvas,
    const Model* model,
    uint8_t row,
    void (*button)(Canvas* canvas, const char* str)) {
    if(row < ROW_FIRST) {
        button(canvas, "All");
    } else {
        const char letter[] = {row_letter(model, row), '\0'};
        button(canvas, letter);
    }
}

static void subghz_ignore_list_draw(Canvas* canvas, void* _model) {
    const Model* model = _model;
    canvas_clear(canvas);
    canvas_set_font(canvas, FontSecondary);

    for(uint8_t i = 0; i < ROWS_ON_SCREEN; i++) {
        const uint8_t index = model->top + i;
        const Row* row = &model->rows[index];
        int32_t y = i * ROW_HEIGHT;
        if((index >= ROW_FIRST) && (model->top < ROW_FIRST)) {
            y += LINE_HEIGHT;
            if(index == ROW_FIRST) canvas_draw_line(canvas, 0, y - 2, 122, y - 2);
        }
        if(index == model->cursor) {
            canvas_draw_rbox(canvas, 0, y, 123, ROW_HEIGHT, 1);
            canvas_set_color(canvas, ColorWhite);
        }
        if(index < ROW_FIRST) {
            canvas_draw_str(
                canvas, 4, y + 9, (index == ROW_LISTEN_ALL) ? "Listen to all" : "Ignore all");
        } else {
            canvas_draw_frame(canvas, 3, y + 2, 8, 8);
            if(row->state != RowListened) {
                canvas_draw_line(canvas, 5, y + 4, 8, y + 7);
                canvas_draw_line(canvas, 8, y + 4, 5, y + 7);
            }
            canvas_draw_str(canvas, 15, y + 9, row->protocol->name);
        }
        canvas_set_color(canvas, ColorBlack);
    }
    elements_scrollbar_pos(canvas, 128, 0, 49, model->cursor, model->count);

    draw_section_button(canvas, model, section_previous(model), elements_button_left);
    draw_section_button(canvas, model, section_next(model), elements_button_right);
    if(model->cursor < ROW_FIRST) {
        elements_button_center(canvas, (model->cursor == model->undo_row) ? "Undo" : "Apply");
    } else {
        elements_button_center(
            canvas, (model->rows[model->cursor].state != RowListened) ? "Listen" : "Ignore");
    }
}

static void press_ok(Model* model) {
    Row* row = &model->rows[model->cursor];
    model->changed = true;

    if(model->cursor >= ROW_FIRST) {
        row->state = (row->state != RowListened) ? RowListened : RowMarked;
        model->undo_row = ROW_NONE;
    } else if(model->cursor == model->undo_row) {
        for(uint8_t i = ROW_FIRST; i < model->count; i++) {
            model->rows[i].state = model->rows[i].undo;
        }
        model->undo_row = ROW_NONE;
    } else {
        for(uint8_t i = ROW_FIRST; i < model->count; i++) {
            model->rows[i].undo = model->rows[i].state;
            model->rows[i].state = (model->cursor == ROW_IGNORE_ALL) ? RowMarked : RowListened;
        }
        model->undo_row = model->cursor;
    }
}

static void scroll_to_cursor(Model* model) {
    // One row of context on both sides
    const int32_t top = CLAMP(model->top, model->cursor - 1, model->cursor - (ROWS_ON_SCREEN - 2));
    model->top = CLAMP(top, model->count - ROWS_ON_SCREEN, 0);
}

static bool subghz_ignore_list_input(InputEvent* event, void* context) {
    UNUSED(context);
    if((event->type != InputTypeShort) && (event->type != InputTypeRepeat)) return false;
    if(event->key == InputKeyBack) return false;

    with_view_model(
        view,
        Model * model,
        {
            switch(event->key) {
            case InputKeyUp:
                model->cursor = (model->cursor + model->count - 1) % model->count;
                break;
            case InputKeyDown:
                model->cursor = (model->cursor + 1) % model->count;
                break;
            case InputKeyLeft:
                model->cursor = section_previous(model);
                break;
            case InputKeyRight:
                model->cursor = section_next(model);
                break;
            default:
                if(event->type == InputTypeShort) press_ok(model);
                break;
            }
            scroll_to_cursor(model);
        },
        true);
    return true;
}

// RAW and BinRAW are not protocols, and BinRAW has a switch of its own
static bool is_listed(const SubGhzProtocol* protocol) {
    return protocol && ((protocol->type == SubGhzProtocolTypeStatic) ||
                        (protocol->type == SubGhzProtocolTypeDynamic));
}

static bool row_is_before(const Row* a, const Row* b) {
    if(a->state != b->state) return a->state != RowListened;
    return strcasecmp(a->protocol->name, b->protocol->name) < 0;
}

// Reads the history without its lock: RX is off while a plugin is open
static const SubGhzProtocol* selected_signal_protocol(SubGhz* subghz) {
    if(!subghz->history_item_open) return NULL;
    const SubGhzProtocol* protocol = subghz_protocol_registry_get_by_name(
        &subghz_protocol_registry,
        subghz_history_get_protocol_name(subghz->history, subghz->idx_menu_chosen));
    return is_listed(protocol) ? protocol : NULL;
}

// Adds the protocols in the file to list (can be NULL), and all other names to unknown_names.
// NULL at the end of the file, or why there may be more in it
SECOND_SECTION static const char*
    read_names(File* file, SubGhzIgnoreList* list, FuriString* line) {
    // Not a buffered stream: that takes 1 KB in one piece, and Read may have left none
    char text[32];
    size_t size;
    do {
        size = storage_file_read(file, text, sizeof(text));
        // Asked every time, because the next read can succeed and hide the error
        if(storage_file_get_error(file) != FSE_OK) return storage_file_get_error_desc(file);
        // The last line may lack its line end
        if(!size) text[0] = '\n';

        for(size_t i = 0; i < MAX(size, 1U); i++) {
            if(text[i] != '\n') {
                // UTF-16 or a damaged file: saving would stop at the zero and lose the rest. 0xEF
                // starts a BOM, which would hide the first name
                if((text[i] == '\0') || (text[i] == '\xEF')) return "not plain text";
                // Not only when the line ends: a long one takes memory too
                if(furi_string_size(unknown_names) + furi_string_size(line) >= KEPT_SIZE_MAX) {
                    return "too many unknown names";
                }
                furi_string_push_back(line, text[i]);
                continue;
            }
            furi_string_trim(line);
            const SubGhzProtocol* protocol = subghz_protocol_registry_get_by_name(
                &subghz_protocol_registry, furi_string_get_cstr(line));
            if(protocol) {
                if(list) subghz_ignore_list_set(list, protocol, true);
            } else if(!furi_string_empty(line)) {
                furi_string_push_back(line, '\n');
                furi_string_cat(unknown_names, line);
            }
            furi_string_reset(line);
        }
    } while(size);
    return NULL;
}

// False if there may be more in the file
SECOND_SECTION static bool read_file(SubGhzIgnoreList* list) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    FuriString* line = furi_string_alloc();

    FS_Error error = storage_common_stat(storage, SUBGHZ_IGNORE_LIST_PATH, NULL);
    // A save that was cut off while it replaced the file has left the only copy here
    if(error == FSE_NOT_EXIST) {
        error = storage_common_rename(storage, TMP_PATH, SUBGHZ_IGNORE_LIST_PATH);
        if(error == FSE_OK) FURI_LOG_W(TAG, "Took back the last save");
    }

    const char* problem = NULL;
    if(error == FSE_OK) {
        problem = storage_file_open(file, SUBGHZ_IGNORE_LIST_PATH, FSAM_READ, FSOM_OPEN_EXISTING) ?
                      read_names(file, list, line) :
                      storage_file_get_error_desc(file);
    } else if(error != FSE_NOT_EXIST) {
        problem = filesystem_api_error_get_desc(error);
    }
    if(problem) FURI_LOG_E(TAG, "Cannot read: %s", problem);

    furi_string_free(line);
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    return problem == NULL;
}

static bool write_text(File* file, const char* text) {
    const size_t size = strlen(text);
    return storage_file_write(file, text, size) == size;
}

static bool write_file(const SubGhzIgnoreList* list) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    // Not over the old file, or a failure here would lose the names in it
    bool written = storage_file_open(file, TMP_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS);
    const size_t count = subghz_protocol_registry_count(&subghz_protocol_registry);
    for(size_t i = 0; written && (i < count); i++) {
        const SubGhzProtocol* protocol =
            subghz_protocol_registry_get_by_index(&subghz_protocol_registry, i);
        if(subghz_ignore_list_get(list, protocol)) {
            written = write_text(file, protocol->name) && write_text(file, "\n");
        }
    }
    // Last: a protocol behind them would count towards the limit too, and a list that was saved
    // must open again
    written = written && write_text(file, furi_string_get_cstr(unknown_names));
    // The last bytes can fail here
    written = storage_file_close(file) && written;
    storage_file_free(file);
    if(written) {
        written = storage_common_rename(storage, TMP_PATH, SUBGHZ_IGNORE_LIST_PATH) == FSE_OK;
    } else {
        storage_common_remove(storage, TMP_PATH);
    }
    furi_record_close(RECORD_STORAGE);
    return written;
}

SECOND_SECTION static void save(SubGhz* subghz, bool on) {
    SubGhzLastSettings* settings = subghz->last_settings;
    settings->ignore_list_on = on && !subghz_ignore_list_is_empty(subghz->ignore_list);

    const bool written = write_file(subghz->ignore_list);
    // The old options are entries in the file now
    if(written) settings->ignore_filter = 0;

    subghz->ignore_list_unsaved = !subghz_last_settings_save(settings) || !written;
    if(subghz->ignore_list_unsaved) {
        dialog_message_show_storage_error(subghz->dialogs, "Cannot save\nIgnore List");
    }
}

SECOND_SECTION static void ask_about_signal(SubGhz* subghz, const SubGhzProtocol* protocol) {
    // While the switch is off the protocol is heard, on the list or not
    const bool on = subghz->last_settings->ignore_list_on;
    const bool ignored = on && subghz_ignore_list_get(subghz->ignore_list, protocol);
    const char* text = "Ignore all its signals?\nTo undo: Ignore List";
    if(ignored) {
        text = "Listen to it again?\nTo undo: Ignore List";
    } else if(!on && !subghz_ignore_list_is_empty(subghz->ignore_list)) {
        text = "Ignore all its signals?\nThe whole list turns ON";
    }

    DialogMessage* message = dialog_message_alloc();
    dialog_message_set_header(message, protocol->name, 64, 3, AlignCenter, AlignTop);
    dialog_message_set_text(message, text, 64, 32, AlignCenter, AlignCenter);
    // Nothing on OK: whoever held it by mistake presses it again
    dialog_message_set_buttons(message, "Back", NULL, ignored ? "Listen" : "Ignore");
    const bool agreed = dialog_message_show(subghz->dialogs, message) == DialogMessageButtonRight;
    dialog_message_free(message);

    if(agreed) {
        subghz_ignore_list_set(subghz->ignore_list, protocol, !ignored);
        save(subghz, true);
    }
}

static void open_list(SubGhz* subghz, const SubGhzProtocol* signal) {
    const size_t registry_count = subghz_protocol_registry_count(&subghz_protocol_registry);
    Row* rows = malloc((ROW_FIRST + registry_count) * sizeof(Row));
    uint8_t count = ROW_FIRST;
    uint8_t first_listened = ROW_FIRST;
    for(size_t i = 0; i < registry_count; i++) {
        const SubGhzProtocol* protocol =
            subghz_protocol_registry_get_by_index(&subghz_protocol_registry, i);
        if(!is_listed(protocol)) continue;
        const Row row = {
            .protocol = protocol,
            .state = subghz_ignore_list_get(subghz->ignore_list, protocol) ? RowIgnored :
                                                                             RowListened,
        };
        uint8_t place = count++;
        for(; (place > ROW_FIRST) && row_is_before(&row, &rows[place - 1]); place--) {
            rows[place] = rows[place - 1];
        }
        rows[place] = row;
        if(row.state != RowListened) first_listened++;
    }

    view = view_alloc();
    view_allocate_model(view, ViewModelTypeLocking, sizeof(Model));
    view_set_draw_callback(view, subghz_ignore_list_draw);
    view_set_input_callback(view, subghz_ignore_list_input);
    with_view_model(
        view,
        Model * model,
        {
            model->rows = rows;
            model->count = count;
            model->first_listened = first_listened;
            model->undo_row = ROW_NONE;
            // Even if the user only looks: the old options have to get into the file, and a
            // failed save is tried again
            model->changed = (subghz->last_settings->ignore_filter != 0) ||
                             subghz->ignore_list_unsaved;
            // Not on an action, where a quick OK would change everything
            model->cursor = ROW_FIRST;
            for(uint8_t i = ROW_FIRST; i < count; i++) {
                if(rows[i].protocol == signal) model->cursor = i;
            }
            scroll_to_cursor(model);
        },
        false);

    view_dispatcher_add_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList, view);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList);
}

void subghz_scene_ignore_list_on_enter(void* context) {
    SubGhz* subghz = context;
    unknown_names = furi_string_alloc();
    // The file can have more than the list in memory: the card was inserted late, a read error cut
    // the list short, or the last save was cut off. Saving would lose that. Not after a failed
    // save, when the list in memory is the newer one
    if(!read_file(subghz->ignore_list_unsaved ? NULL : subghz->ignore_list)) {
        dialog_message_show_storage_error(subghz->dialogs, "Cannot read\nIgnore List");
        view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventSceneExit);
        return;
    }

    const SubGhzProtocol* signal = selected_signal_protocol(subghz);
    // Config opens the list. Without it, OK was held on this signal in Read
    if(signal &&
       !scene_manager_has_previous_scene(subghz->scene_manager, SubGhzSceneReceiverConfig)) {
        ask_about_signal(subghz, signal);
        view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventSceneExit);
    } else {
        open_list(subghz, signal);
    }
}

bool subghz_scene_ignore_list_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

static void close_list(SubGhz* subghz) {
    // Off our view before it goes: a dispatcher left without one ends the app
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdWidget);
    view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList);

    Model* model = view_get_model(view);
    Row* rows = model->rows;
    const bool changed = model->changed;
    bool marked = false;
    for(uint8_t i = ROW_FIRST; i < model->count; i++) {
        subghz_ignore_list_set(
            subghz->ignore_list, rows[i].protocol, rows[i].state != RowListened);
        marked |= rows[i].state == RowMarked;
    }
    view_commit_model(view, false);
    view_free(view);
    view = NULL;
    free(rows);

    // Last, because on top of a full Read it needs the heap that was just freed
    if(changed) save(subghz, marked || subghz->last_settings->ignore_list_on);
}

void subghz_scene_ignore_list_on_exit(void* context) {
    if(view) close_list(context);
    furi_string_free(unknown_names);
}

SUBGHZ_SCENE_PLUGIN_DEFINE(ignore_list)
