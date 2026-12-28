#include <subghz/subghz_i.h>
#include <gui/elements.h>
#include <lib/subghz/subghz_protocol_registry.h>
#include <toolbox/stream/file_stream.h>

#define TAG "SubGhzSceneIgnoreList"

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
} Row;

typedef struct {
    Row* rows;
    uint8_t count;
    uint8_t first_listened; // Rows are not sorted again while the list is open
    uint8_t cursor;
    uint8_t top;

    uint8_t undo_row; // The action row that can be undone, or ROW_NONE
    bool undo_on;

    bool question; // About the row under the cursor, instead of the list
    bool on;
    bool changed;
} Model;

static View* view = NULL;

// Several names start with a small letter
static char row_letter(const Model* model, uint8_t row) {
    const char letter = model->rows[row].protocol->name[0];
    return ((letter >= 'a') && (letter <= 'z')) ? (letter - 'a' + 'A') : letter;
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
    const char letter[] = {(row < ROW_FIRST) ? '\0' : row_letter(model, row), '\0'};
    button(canvas, (row < ROW_FIRST) ? "All" : letter);
}

static void draw_question(Canvas* canvas, const Row* row) {
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str_aligned(canvas, 64, 12, AlignCenter, AlignBottom, row->protocol->name);
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str_aligned(
        canvas,
        64,
        27,
        AlignCenter,
        AlignBottom,
        row->ignored ? "Listen to it again?" : "Ignore all its signals?");
    canvas_draw_str_aligned(canvas, 64, 40, AlignCenter, AlignBottom, "To undo: Ignore List");
    elements_button_left(canvas, "Back");
    elements_button_right(canvas, row->ignored ? "Listen" : "Ignore");
}

static void draw_list(Canvas* canvas, const Model* model) {
    canvas_set_font(canvas, FontSecondary);

    for(uint8_t i = 0; i < ROWS_ON_SCREEN; i++) {
        const uint8_t index = model->top + i;
        const Row* row = &model->rows[index];
        int32_t y = i * ROW_HEIGHT;
        if((index >= ROW_FIRST) && (model->top < ROW_FIRST)) y += LINE_HEIGHT;

        if((index == ROW_FIRST) && (i != 0)) {
            canvas_draw_line(canvas, 0, y - 2, 122, y - 2);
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

static void subghz_ignore_list_draw(Canvas* canvas, void* _model) {
    const Model* model = _model;
    canvas_clear(canvas);
    if(model->question) {
        draw_question(canvas, &model->rows[model->cursor]);
    } else {
        draw_list(canvas, model);
    }
}

static void press_ok(Model* model) {
    Row* row = &model->rows[model->cursor];
    model->changed = true;

    if(model->cursor >= ROW_FIRST) {
        row->ignored = !row->ignored;
        // A mark that does nothing would look like a bug
        if(row->ignored) model->on = true;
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
    if(model->cursor <= model->top) {
        model->top = model->cursor ? (model->cursor - 1) : 0;
    } else if(model->cursor >= model->top + ROWS_ON_SCREEN - 1) {
        model->top = model->cursor - (ROWS_ON_SCREEN - 2);
    }
    model->top = MIN(model->top, model->count - ROWS_ON_SCREEN);
}

static bool subghz_ignore_list_input(InputEvent* event, void* context) {
    UNUSED(context);
    if((event->type != InputTypeShort) && (event->type != InputTypeRepeat)) return false;
    if(event->key == InputKeyBack) return false;

    bool leave = false;
    with_view_model(
        view,
        Model * model,
        {
            if(model->question) {
                // OK does nothing: whoever held it by mistake presses it again
                if(event->type == InputTypeShort) {
                    if(event->key == InputKeyRight) press_ok(model);
                    leave = (event->key == InputKeyRight) || (event->key == InputKeyLeft);
                }
            } else {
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
            }
        },
        true);

    // Leave the way Back does. Changing the scene from here would unmap this code while it runs
    if(leave) event->key = InputKeyBack;
    return !leave;
}

// RAW and BinRAW are not protocols, and BinRAW has a switch of its own
static bool is_listed(const SubGhzProtocol* protocol) {
    return (protocol->type == SubGhzProtocolTypeStatic) ||
           (protocol->type == SubGhzProtocolTypeDynamic);
}

// Ignored protocols first, then by name
static bool row_is_before(const Row* a, const Row* b) {
    if(a->ignored != b->ignored) return a->ignored;
    return strcasecmp(a->protocol->name, b->protocol->name) < 0;
}

static const SubGhzProtocol* selected_signal_protocol(SubGhz* subghz) {
    const SubGhzProtocol* protocol = NULL;
    furi_mutex_acquire(subghz->history_mutex, FuriWaitForever);
    if(subghz->idx_menu_chosen < subghz_history_get_item(subghz->history)) {
        protocol = subghz_protocol_registry_get_by_name(
            &subghz_protocol_registry,
            subghz_history_get_protocol_name(subghz->history, subghz->idx_menu_chosen));
    }
    furi_mutex_release(subghz->history_mutex);
    return protocol;
}

void subghz_scene_ignore_list_on_enter(void* context) {
    SubGhz* subghz = context;

    const SubGhzIgnoreListOpen open =
        scene_manager_get_scene_state(subghz->scene_manager, SubGhzSceneIgnoreList);
    const SubGhzProtocol* signal =
        (open == SubGhzIgnoreListOpenTop) ? NULL : selected_signal_protocol(subghz);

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
            // Not on an action, where a quick OK would change everything
            model->cursor = ROW_FIRST;
            for(uint8_t i = ROW_FIRST; i < count; i++) {
                if(rows[i].protocol == signal) {
                    model->cursor = i;
                    model->question = open == SubGhzIgnoreListOpenQuestion;
                }
            }
            scroll_to_cursor(model);
        },
        false);

    view_dispatcher_add_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList, view);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList);
}

bool subghz_scene_ignore_list_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

static bool subghz_ignore_list_save(const Model* model) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    Stream* stream = file_stream_alloc(storage);
    FuriString* line = furi_string_alloc();
    FuriString* text = furi_string_alloc();

    // Keep the lines that have no row here, such as protocols of another firmware version
    if(file_stream_open(stream, SUBGHZ_IGNORE_LIST_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        while(stream_read_line(stream, line)) {
            furi_string_trim(line, " \n");
            const SubGhzProtocol* protocol = subghz_protocol_registry_get_by_name(
                &subghz_protocol_registry, furi_string_get_cstr(line));
            if(!furi_string_empty(line) && !(protocol && is_listed(protocol))) {
                furi_string_cat_printf(text, "%s\n", furi_string_get_cstr(line));
            }
        }
    }
    file_stream_close(stream);

    for(uint8_t i = ROW_FIRST; i < model->count; i++) {
        if(model->rows[i].ignored) {
            furi_string_cat_printf(text, "%s\n", model->rows[i].protocol->name);
        }
    }

    const bool saved =
        file_stream_open(stream, SUBGHZ_IGNORE_LIST_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS) &&
        (stream_write_string(stream, text) == furi_string_size(text)) && file_stream_close(stream);

    furi_string_free(text);
    furi_string_free(line);
    stream_free(stream);
    furi_record_close(RECORD_STORAGE);
    return saved;
}

void subghz_scene_ignore_list_on_exit(void* context) {
    SubGhz* subghz = context;

    // Off our view before it goes: a dispatcher left without one ends the app
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdWidget);
    view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdIgnoreList);

    Model* model = view_get_model(view);
    if(model->changed) {
        for(uint8_t i = ROW_FIRST; i < model->count; i++) {
            subghz_ignore_list_set(
                subghz->ignore_list, model->rows[i].protocol, model->rows[i].ignored);
        }
        subghz->last_settings->ignore_list_on = model->on &&
                                                !subghz_ignore_list_is_empty(subghz->ignore_list);
        if(subghz_ignore_list_save(model)) {
            // The old options are entries in the file now
            subghz->last_settings->ignore_filter = 0;
        } else {
            FURI_LOG_E(TAG, "Save failed");
            dialog_message_show_storage_error(subghz->dialogs, "Cannot save\nIgnore List");
        }
        subghz_last_settings_save(subghz->last_settings);
    }
    free(model->rows);
    view_commit_model(view, false);
    view_free(view);
    view = NULL;
}

SUBGHZ_SCENE_PLUGIN_DEFINE(ignore_list)
