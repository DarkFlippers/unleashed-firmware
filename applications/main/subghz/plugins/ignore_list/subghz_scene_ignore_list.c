#include <ctype.h>
#include <subghz/subghz_i.h>
#include <gui/elements.h>
#include <lib/subghz/subghz_protocol_registry.h>
#include <toolbox/stream/buffered_file_stream.h>

#define ROW_HEIGHT     12
#define ROWS_ON_SCREEN 4
// What four rows leave free above the buttons. The line below the actions goes there
#define LINE_HEIGHT    3

// The first two rows change every protocol at once
#define ROW_LISTEN_ALL 0
#define ROW_IGNORE_ALL 1
#define ROW_FIRST      2
#define ROW_NONE       0xFF

typedef struct {
    const SubGhzProtocol* protocol;
    bool ignored;
    bool undo;
    bool marked; // On its own, not by "Ignore all"
} Row;

typedef struct {
    Row* rows;
    uint8_t count;
    uint8_t first_listened; // Rows are not sorted again while the list is open
    uint8_t cursor;
    uint8_t top;

    uint8_t undo_row; // The action row that can be undone, or ROW_NONE
    bool undo_on;

    bool on;
    bool changed;
} Model;

static View* view = NULL;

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
            if(row->ignored) {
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
        elements_button_center(canvas, model->rows[model->cursor].ignored ? "Listen" : "Ignore");
    }
}

static void press_ok(Model* model) {
    Row* row = &model->rows[model->cursor];
    model->changed = true;

    if(model->cursor >= ROW_FIRST) {
        row->ignored = !row->ignored;
        row->marked = row->ignored;
        model->undo_row = ROW_NONE;
    } else if(model->cursor == model->undo_row) {
        for(uint8_t i = ROW_FIRST; i < model->count; i++) {
            model->rows[i].ignored = model->rows[i].undo;
        }
        model->on = model->undo_on;
        model->undo_row = ROW_NONE;
    } else {
        const bool ignore = model->cursor == ROW_IGNORE_ALL;
        for(uint8_t i = ROW_FIRST; i < model->count; i++) {
            model->rows[i].undo = model->rows[i].ignored;
            model->rows[i].ignored = ignore;
        }
        model->undo_on = model->on;
        model->on = ignore;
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
    if(a->ignored != b->ignored) return a->ignored;
    return strcasecmp(a->protocol->name, b->protocol->name) < 0;
}

static const SubGhzProtocol* selected_signal_protocol(SubGhz* subghz) {
    if(!scene_manager_has_previous_scene(subghz->scene_manager, SubGhzSceneReceiver) ||
       (subghz->idx_menu_chosen >= subghz_history_get_item(subghz->history))) {
        return NULL;
    }
    const SubGhzProtocol* protocol = subghz_protocol_registry_get_by_name(
        &subghz_protocol_registry,
        subghz_history_get_protocol_name(subghz->history, subghz->idx_menu_chosen));
    return is_listed(protocol) ? protocol : NULL;
}

// Saving replaces the file, and the list in memory can lack some of it: the card was inserted
// late, or a read error cut the list short. Into a copy, because a new list that stays could land
// in the room of the send block, which then could not be taken back
static void add_entries_on_card(SubGhzIgnoreList* list) {
    SubGhzIgnoreList* on_card = subghz_ignore_list_alloc();
    for(size_t i = 0; i < subghz_protocol_registry_count(&subghz_protocol_registry); i++) {
        const SubGhzProtocol* protocol =
            subghz_protocol_registry_get_by_index(&subghz_protocol_registry, i);
        if(subghz_ignore_list_get(on_card, protocol)) {
            subghz_ignore_list_set(list, protocol, true);
        }
    }
    subghz_ignore_list_free(on_card);
}

static bool write_file(const SubGhzIgnoreList* list) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    Stream* stream = buffered_file_stream_alloc(storage);
    FuriString* line = furi_string_alloc();
    FuriString* text = furi_string_alloc();

    // Keep the lines that have no row here, such as protocols of another firmware version
    if(buffered_file_stream_open(stream, SUBGHZ_IGNORE_LIST_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        while(stream_read_line(stream, line)) {
            furi_string_trim(line);
            const SubGhzProtocol* protocol = subghz_protocol_registry_get_by_name(
                &subghz_protocol_registry, furi_string_get_cstr(line));
            if(!furi_string_empty(line) && !is_listed(protocol)) {
                furi_string_cat_printf(text, "%s\n", furi_string_get_cstr(line));
            }
        }
    }
    // A read error looks like the end of the file, and the lines after it would be lost
    const FS_Error error = buffered_file_stream_get_error(stream);
    buffered_file_stream_close(stream);

    for(size_t i = 0; i < subghz_protocol_registry_count(&subghz_protocol_registry); i++) {
        const SubGhzProtocol* protocol =
            subghz_protocol_registry_get_by_index(&subghz_protocol_registry, i);
        if(is_listed(protocol) && subghz_ignore_list_get(list, protocol)) {
            furi_string_cat_printf(text, "%s\n", protocol->name);
        }
    }

    const bool written = ((error == FSE_OK) || (error == FSE_NOT_EXIST)) &&
                         buffered_file_stream_open(
                             stream, SUBGHZ_IGNORE_LIST_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS) &&
                         (stream_write_string(stream, text) == furi_string_size(text)) &&
                         buffered_file_stream_close(stream);

    furi_string_free(text);
    furi_string_free(line);
    stream_free(stream);
    furi_record_close(RECORD_STORAGE);
    return written;
}

static void save(SubGhz* subghz, bool on) {
    SubGhzLastSettings* settings = subghz->last_settings;
    settings->ignore_list_on = on && !subghz_ignore_list_is_empty(subghz->ignore_list);

    const bool written = write_file(subghz->ignore_list);
    subghz->ignore_list_unsaved = !written;
    // The old options are entries in the file now
    if(written) settings->ignore_filter = 0;

    if(!subghz_last_settings_save(settings) || !written) {
        dialog_message_show_storage_error(subghz->dialogs, "Cannot save\nIgnore List");
    }
}

static void ask_about_signal(SubGhz* subghz, const SubGhzProtocol* protocol) {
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
            .ignored = subghz_ignore_list_get(subghz->ignore_list, protocol),
        };
        uint8_t place = count++;
        for(; (place > ROW_FIRST) && row_is_before(&row, &rows[place - 1]); place--) {
            rows[place] = rows[place - 1];
        }
        rows[place] = row;
        if(row.ignored) first_listened++;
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
            model->on = subghz->last_settings->ignore_list_on;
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
    // After a failed save the file still has what the user took off the list
    if(!subghz->ignore_list_unsaved) add_entries_on_card(subghz->ignore_list);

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

void subghz_scene_ignore_list_on_exit(void* context) {
    SubGhz* subghz = context;
    if(!view) return;

    // Off our view before it goes: a dispatcher left without one ends the app
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdWidget);
    view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList);

    Model* model = view_get_model(view);
    if(model->changed) {
        bool on = model->on;
        for(uint8_t i = ROW_FIRST; i < model->count; i++) {
            const Row* row = &model->rows[i];
            subghz_ignore_list_set(subghz->ignore_list, row->protocol, row->ignored);
            // A mark that does nothing would look like a bug
            if(row->ignored && row->marked) on = true;
        }
        save(subghz, on);
    }
    free(model->rows);
    view_commit_model(view, false);
    view_free(view);
    view = NULL;
}

SUBGHZ_SCENE_PLUGIN_DEFINE(ignore_list)
