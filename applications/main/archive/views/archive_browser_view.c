#include "assets_icons.h"
#include <gui/modules/file_breadcrumb_i.h>
#include <gui/modules/file_browser_i.h>
#include "toolbox/path.h"
#include <furi.h>
#include "archive_browser_view.h"
#include "../helpers/archive_browser.h"

#define TAG             "Archive"
#define SCROLL_INTERVAL (333)
#define SCROLL_DELAY    (2)

static const char* ArchiveTabNames[] = {
    [ArchiveTabFavorites] = "Favorites",
    [ArchiveTabIButton] = "iButton",
    [ArchiveTabNFC] = "NFC",
    [ArchiveTabSubGhz] = "Sub-GHz",
    [ArchiveTabSubGhzRemote] = "SubRem",
    [ArchiveTabLFRFID] = "RFID LF",
    [ArchiveTabInfrared] = "Infrared",
    [ArchiveTabBadUsb] = "Bad USB",
    [ArchiveTabPhone] = "Phone",
    [ArchiveTabU2f] = "U2F",
    [ArchiveTabApplications] = "Apps",
    [ArchiveTabInternal] = "Internal",
    [ArchiveTabBrowser] = "Browser",
};

static const Icon* ArchiveItemIcons[] = {
    [ArchiveFileTypeIButton] = &I_ibutt_10px,
    [ArchiveFileTypeNFC] = &I_Nfc_10px,
    [ArchiveFileTypeSubGhz] = &I_sub1_10px,
    [ArchiveFileTypeSubGhzRemote] = &I_subrem_10px,
    [ArchiveFileTypeLFRFID] = &I_125_10px,
    [ArchiveFileTypeInfrared] = &I_ir_10px,
    [ArchiveFileTypeBadUsb] = &I_badusb_10px,
    [ArchiveFileTypePhone] = &I_phone_10px,
    [ArchiveFileTypeU2f] = &I_u2f_10px,
    [ArchiveFileTypeT5577] = &I_t5577_10px,
    [ArchiveFileTypeApplication] = &I_Apps_10px,
    [ArchiveFileTypeSetting] = &I_settings_10px,
    [ArchiveFileTypeUpdateManifest] = &I_update_10px,
    [ArchiveFileTypeFolder] = &I_dir_10px,
    [ArchiveFileTypeUnknown] = &I_unknown_10px,
    [ArchiveFileTypeLoading] = &I_loading_10px,
    [ArchiveFileTypeJS] = &I_js_script_10px,
};

void archive_browser_set_callback(
    ArchiveBrowserView* browser,
    ArchiveBrowserViewCallback callback,
    void* context) {
    furi_assert(browser);
    furi_assert(callback);
    browser->callback = callback;
    browser->context = context;
}

// Fixed actions hold IDs only. Visible labels are shared in Flash, never copied to heap.
#define ARCHIVE_MENU_UNPIN 0x80
static_assert(ArchiveBrowserEventExit < ARCHIVE_MENU_UNPIN, "Action IDs must fit in 7 bits");

static const char* const archive_action_labels[] = {
    [ArchiveBrowserEventFileMenuRun] = "Run",
    [ArchiveBrowserEventFileMenuPin] = "Pin",
    [ArchiveBrowserEventFileMenuRename] = "Rename",
    [ArchiveBrowserEventFileMenuNewDir] = "NewDir",
    [ArchiveBrowserEventFileMenuCut] = "Cut",
    [ArchiveBrowserEventFileMenuCopy] = "Copy",
    [ArchiveBrowserEventFileMenuPaste_Cut] = "Paste",
    [ArchiveBrowserEventFileMenuPaste_Copy] = "Paste",
    [ArchiveBrowserEventFileMenuDelete] = "Delete",
    [ArchiveBrowserEventFileMenuInfo] = "Info",
    [ArchiveBrowserEventFileMenuShow] = "Show",
    [ArchiveBrowserEventEnterFavMove] = "Move",
};

static void archive_push_action(ArchiveBrowserViewModel* model, uint8_t action) {
    furi_check(model->menu_count < MENU_ITEMS);
    model->context_menu[model->menu_count++] = action;
}

static void archive_prepare_manage_menu(ArchiveBrowserViewModel* model) {
    if(model->clipboard_mode == CLIPBOARD_MODE_CUT) {
        archive_push_action(model, ArchiveBrowserEventFileMenuPaste_Cut);
    } else if(model->clipboard_mode == CLIPBOARD_MODE_COPY) {
        archive_push_action(model, ArchiveBrowserEventFileMenuPaste_Copy);
    } else if(model->clipboard_mode == CLIPBOARD_MODE_OFF && model->item_cnt) {
        archive_push_action(model, ArchiveBrowserEventFileMenuCut);
        archive_push_action(model, ArchiveBrowserEventFileMenuCopy);
    }
    archive_push_action(model, ArchiveBrowserEventFileMenuNewDir);
    if(model->item_cnt) {
        archive_push_action(model, ArchiveBrowserEventFileMenuRename);
        archive_push_action(model, ArchiveBrowserEventFileMenuDelete);
    }
}

static void archive_prepare_item_menu(ArchiveBrowserViewModel* model) {
    if(!model->menu_count) {
        // Context menu is empty, init array
        uint8_t item_pin = ArchiveBrowserEventFileMenuPin;

        // Need init context menu
        ArchiveFile_t* selected =
            archive_is_item_in_array(model, model->item_idx) ?
                files_array_get(model->files, model->item_idx - model->array_offset) :
                NULL;

        if(selected && ((selected->fav) || (model->tab_idx == ArchiveTabFavorites))) {
            item_pin |= ARCHIVE_MENU_UNPIN;
        }

        if(!selected) {
            // Nothing selected, an empty folder or a list still loading: the menu can only
            // offer what needs no file. Without this the empty array is read anyway
            model->menu_file_manage = true;
            model->menu_can_switch = false;
            archive_prepare_manage_menu(model);
        } else if(selected->type == ArchiveFileTypeFolder) {
            // Folder
            //FURI_LOG_D(TAG, "Directory type");

            //model->menu_file_manage = true;
            model->menu_can_switch = true;

            if(model->menu_file_manage) {
                // { Copy/Cut, Paste } NewDir, Rename, Delete
                archive_prepare_manage_menu(model);
            } else {
                archive_push_action(model, item_pin);
                if(model->tab_idx == ArchiveTabFavorites) {
                    archive_push_action(model, ArchiveBrowserEventEnterFavMove);
                }
            }
        } else if(!archive_is_known_app(selected->type)) {
            // UnKnown app type
            //FURI_LOG_D(TAG, "Unknown type");
            model->menu_can_switch = true;
            if(model->menu_file_manage) {
                // { Copy/Cut, Paste } NewDir, Rename, Delete
                archive_prepare_manage_menu(model);
            } else {
                // Info, [Show],
                archive_push_action(model, ArchiveBrowserEventFileMenuInfo);
                if(selected->is_text_file) {
                    archive_push_action(model, ArchiveBrowserEventFileMenuShow);
                }
            }

        } else if(model->tab_idx == ArchiveTabFavorites) {
            // Favorites tab
            // Run, Unpin, [Show], Move

            //FURI_LOG_D(TAG, "ArchiveTabFavorites");

            model->menu_can_switch = false;
            archive_push_action(model, ArchiveBrowserEventFileMenuRun);
            archive_push_action(model, item_pin);
            if(archive_file_type_is_showable(selected->type)) {
                archive_push_action(model, ArchiveBrowserEventFileMenuShow);
            }
            archive_push_action(model, ArchiveBrowserEventEnterFavMove);
        } else if(selected->is_app) {
            // Only U2F?
            // Run, Info, [Show], Pin, Delete
            model->menu_file_manage = false;

            //FURI_LOG_D(TAG, "3 types");
            archive_push_action(model, ArchiveBrowserEventFileMenuRun);
            archive_push_action(model, ArchiveBrowserEventFileMenuInfo);
            if(archive_file_type_is_showable(selected->type)) {
                archive_push_action(model, ArchiveBrowserEventFileMenuShow);
            }
            archive_push_action(model, item_pin);

            archive_push_action(model, ArchiveBrowserEventFileMenuDelete);
        } else {
            // Other
            //FURI_LOG_D(TAG, "All menu");

            model->menu_can_switch = true;
            if(model->menu_file_manage) {
                // { Copy/Cut, Paste } NewDir, Rename, Delete
                archive_prepare_manage_menu(model);
            } else {
                // Run, Pin, Info, [Show]

                archive_push_action(model, ArchiveBrowserEventFileMenuRun);
                archive_push_action(model, item_pin);
                archive_push_action(model, ArchiveBrowserEventFileMenuInfo);
                if(archive_file_type_is_showable(selected->type)) {
                    archive_push_action(model, ArchiveBrowserEventFileMenuShow);
                }
            }
        }
    }
}

static void render_item_menu(Canvas* canvas, ArchiveBrowserViewModel* model) {
    archive_prepare_item_menu(model);
    size_t size_menu = model->menu_count;

    const uint8_t menu_y = 0;
    const uint8_t menu_height = 48;
    const uint8_t line_height = 10;

    canvas_set_color(canvas, ColorWhite);
    uint8_t calc_height = menu_height - ((MENU_ITEMS - size_menu - 1) * line_height);
    canvas_draw_box(canvas, 71, menu_y, 57, calc_height + 4 + 2);
    canvas_set_color(canvas, ColorBlack);

    elements_slightly_rounded_frame(canvas, 70, menu_y, 58, calc_height + 5 + 1);
    canvas_draw_line(canvas, 70, menu_y + 1 + line_height, 128, menu_y + 1 + line_height);
    /*FURI_LOG_D(
        TAG,
        "size_menu: %d, calc_height: %d, menu_idx: %d",
        size_menu,
        calc_height,
        model->menu_idx);*/
    if(model->menu_file_manage) {
        canvas_draw_str(canvas, 82, menu_y + line_height - 1, "Manage");
    } else {
        canvas_draw_str(canvas, 82, menu_y + line_height - 1, "Actions");
    }
    if(model->menu_can_switch) {
        canvas_draw_icon(canvas, 74, menu_y + 2, &I_ButtonLeft_4x7);
        canvas_draw_icon(canvas, 120, menu_y + 2, &I_ButtonRight_4x7);
    }
    for(size_t i = 0; i < size_menu; i++) {
        uint8_t action = model->context_menu[i];
        canvas_draw_str(
            canvas,
            82,
            menu_y + 1 + line_height + (i + 1) * line_height,
            action & ARCHIVE_MENU_UNPIN ? "Unpin" : archive_action_labels[action]);
    }

    canvas_draw_icon(
        canvas, 74, menu_y + 4 + (model->menu_idx + 1) * line_height, &I_ButtonRight_4x7);
}

static void archive_draw_loading(Canvas* canvas, ArchiveBrowserViewModel* model) {
    furi_assert(model);

    uint8_t x = 128 / 2 - 24 / 2;
    uint8_t y = 64 / 2 - 24 / 2;

    canvas_draw_icon(canvas, x, y, &A_Loading_24);
}

static void draw_list(Canvas* canvas, ArchiveBrowserViewModel* model) {
    furi_assert(model);

    size_t array_size = files_array_size(model->files);
    bool scrollbar = model->item_cnt > 4;

    FuriString* str_buf = model->item_cnt ? furi_string_alloc() : NULL;
    for(uint32_t i = 0; i < MIN(model->item_cnt, MENU_ITEMS); ++i) {
        // A virtual root entry might have no leaf name; never reuse the previous row's text.
        furi_string_reset(str_buf);
        int32_t idx = CLAMP((uint32_t)(i + model->list_offset), model->item_cnt, 0u);
        uint8_t x_offset = (model->move_fav && model->item_idx == idx) ? MOVE_OFFSET : 0;

        ArchiveFileTypeEnum file_type = ArchiveFileTypeLoading;
        uint8_t* custom_icon_data = NULL;

        if(archive_is_item_in_array(model, idx)) {
            ArchiveFile_t* file = files_array_get(
                model->files, CLAMP(idx - model->array_offset, (int32_t)(array_size - 1), 0));
            file_type = file->type;
            if(file_type == ArchiveFileTypeApplication) {
                if(file->custom_icon_data) {
                    custom_icon_data = file->custom_icon_data;
                    furi_string_set(str_buf, file->custom_name);
                } else {
                    file_type = ArchiveFileTypeUnknown;
                    path_extract_filename(file->path, str_buf, archive_is_known_app(file->type));
                }
            } else {
                path_extract_filename(file->path, str_buf, archive_is_known_app(file->type));
            }
        } else {
            furi_string_set(str_buf, "---");
        }

        size_t scroll_counter = model->scroll_counter;

        if(model->item_idx == idx) {
            file_browser_draw_row_frame(canvas, x_offset, 15 + i * FRAME_HEIGHT, scrollbar);
            if(scroll_counter < SCROLL_DELAY) {
                scroll_counter = 0;
            } else {
                scroll_counter -= SCROLL_DELAY;
            }
        } else {
            canvas_set_color(canvas, ColorBlack);
            scroll_counter = 0;
        }

        if(custom_icon_data) {
            canvas_draw_bitmap(
                canvas, 2 + x_offset, 16 + i * FRAME_HEIGHT, 11, 10, custom_icon_data);
        } else {
            canvas_draw_icon(
                canvas, 2 + x_offset, 16 + i * FRAME_HEIGHT, ArchiveItemIcons[file_type]);
        }

        elements_scrollable_text_line(
            canvas,
            15 + x_offset,
            24 + i * FRAME_HEIGHT,
            ((scrollbar ? MAX_LEN_PX - 6 : MAX_LEN_PX) - x_offset),
            str_buf,
            scroll_counter,
            (model->item_idx != idx));
    }
    if(str_buf) furi_string_free(str_buf);

    if(scrollbar) {
        elements_scrollbar_pos(canvas, 126, 15, 49, model->item_idx, model->item_cnt);
    }

    if(model->menu) {
        render_item_menu(canvas, model);
    }
}

static void archive_render_status_bar(Canvas* canvas, ArchiveBrowserViewModel* model) {
    furi_assert(model);

    const char* tab_name = ArchiveTabNames[model->tab_idx];
    bool clip = model->clipboard_mode != CLIPBOARD_MODE_OFF;

    const char* scope = archive_get_default_path(model->tab_idx);
    if(!furi_string_start_with_str(model->breadcrumb_path, "/app:")) {
        const char* path = furi_string_get_cstr(model->breadcrumb_path);
        const char* label = model->tab_idx == ArchiveTabBrowser ? NULL : tab_name;
        file_breadcrumb_draw(canvas, path, scope, label, clip ? 82 : 108);
        if(clip) {
            canvas_draw_str(canvas, 83, 10,
                            model->clipboard_mode == CLIPBOARD_MODE_COPY ? "Copy" : "Cut");
        }
        canvas_draw_icon(canvas, 111, 2, &I_ButtonLeft_4x7);
        canvas_draw_icon(canvas, 119, 2, &I_ButtonRight_4x7);
        return;
    }

    canvas_draw_icon(canvas, 0, 0, &I_Background_128x11);

    canvas_set_color(canvas, ColorWhite);
    canvas_draw_box(canvas, 0, 0, 50, 13);
    canvas_draw_box(canvas, 107, 0, 20, 13);

    canvas_set_color(canvas, ColorBlack);
    canvas_draw_rframe(canvas, 0, 0, 51, 13, 1); // frame
    canvas_draw_line(canvas, 49, 1, 49, 11); // shadow right
    canvas_draw_line(canvas, 1, 11, 49, 11); // shadow bottom
    canvas_draw_str_aligned(canvas, 25, 9, AlignCenter, AlignBottom, tab_name);

    canvas_draw_rframe(canvas, 107, 0, 21, 13, 1);
    canvas_draw_line(canvas, 126, 1, 126, 11);
    canvas_draw_line(canvas, 108, 11, 126, 11);

    if(model->move_fav) {
        canvas_draw_icon(canvas, 110, 4, &I_ButtonUp_7x4);
        canvas_draw_icon(canvas, 117, 4, &I_ButtonDown_7x4);
    } else {
        canvas_draw_icon(canvas, 111, 2, &I_ButtonLeft_4x7);
        canvas_draw_icon(canvas, 119, 2, &I_ButtonRight_4x7);
    }

    canvas_set_color(canvas, ColorWhite);
    canvas_draw_dot(canvas, 50, 0);
    canvas_draw_dot(canvas, 127, 0);

    if(clip) {
        canvas_set_color(canvas, ColorWhite);
        canvas_draw_box(canvas, 69, 0, 24, 13);

        canvas_set_color(canvas, ColorBlack);
        canvas_draw_rframe(canvas, 69, 0, 25, 13, 1);
        canvas_draw_line(canvas, 92, 1, 92, 11);
        canvas_draw_line(canvas, 70, 11, 92, 11);
        canvas_draw_str_aligned(
            canvas,
            81,
            9,
            AlignCenter,
            AlignBottom,
            (model->clipboard_mode == CLIPBOARD_MODE_COPY) ? "Copy" : "Cut");

        canvas_set_color(canvas, ColorWhite);
        canvas_draw_dot(canvas, 93, 0);
    }

    canvas_set_color(canvas, ColorBlack);
}

static void archive_view_render(Canvas* canvas, void* mdl) {
    ArchiveBrowserViewModel* model = mdl;
    if(model->breadcrumb_selected) {
        const char* label = model->tab_idx == ArchiveTabBrowser ? NULL : ArchiveTabNames[model->tab_idx];
        file_breadcrumb_draw_chooser(canvas, furi_string_get_cstr(model->breadcrumb_path),
                                    archive_get_default_path(model->tab_idx), label,
                                    model->breadcrumb_selected);
        return;
    }

    archive_render_status_bar(canvas, mdl);

    if(model->folder_loading) {
        archive_draw_loading(canvas, model);
    } else if(model->item_cnt > 0) {
        draw_list(canvas, model);
    } else {
        canvas_draw_str_aligned(
            canvas, GUI_DISPLAY_WIDTH / 2, 40, AlignCenter, AlignCenter, "Empty");
        if(model->menu) {
            render_item_menu(canvas, model);
        }
    }
}

View* archive_browser_get_view(ArchiveBrowserView* browser) {
    furi_assert(browser);
    return browser->view;
}

static bool is_file_list_load_required(ArchiveBrowserViewModel* model) {
    size_t array_size = files_array_size(model->files);

    if((model->list_loading) || (array_size >= model->item_cnt)) {
        return false;
    }

    if((model->array_offset > 0) &&
       (model->item_idx < (model->array_offset + FILE_LIST_BUF_LEN / 4))) {
        return true;
    }

    if(((model->array_offset + array_size) < model->item_cnt) &&
       (model->item_idx > (int32_t)(model->array_offset + array_size - FILE_LIST_BUF_LEN / 4))) {
        return true;
    }

    return false;
}

static inline void
    archive_view_menu_input_processing(ArchiveBrowserView* browser, InputEvent* event) {
    // only InputShort type
    if(event->key == InputKeyUp || event->key == InputKeyDown) {
        with_view_model(
            browser->view,
            ArchiveBrowserViewModel * model,
            {
                // The menu is filled on the first draw, which may not have happened yet
                size_t size_menu = model->menu_count;
                if(size_menu == 0) {
                    // nothing to move through yet
                } else if(event->key == InputKeyUp) {
                    model->menu_idx = ((model->menu_idx - 1) + size_menu) % size_menu;
                } else if(event->key == InputKeyDown) {
                    model->menu_idx = (model->menu_idx + 1) % size_menu;
                }
            },
            true);
    } else if(event->key == InputKeyLeft || event->key == InputKeyRight) {
        with_view_model(
            browser->view,
            ArchiveBrowserViewModel * model,
            {
                if(model->tab_idx != ArchiveTabFavorites) {
                    model->menu_file_manage = !model->menu_file_manage;
                    model->menu_idx = 0;
                    model->menu_count = 0;
                    if(archive_is_item_in_array(model, model->item_idx)) {
                        ArchiveFile_t* selected =
                            files_array_get(model->files, model->item_idx - model->array_offset);
                        selected->fav =
                            archive_is_favorite("%s", furi_string_get_cstr(selected->path));
                    }
                }
            },
            true);
    } else if(event->key == InputKeyOk) {
        uint32_t idx = ArchiveBrowserEventFileMenuNone;
        with_view_model(
            browser->view,
            ArchiveBrowserViewModel * model,
            {
                if(model->menu_idx < model->menu_count) {
                    idx = model->context_menu[model->menu_idx] & ~ARCHIVE_MENU_UNPIN;
                }
            },
            false);
        if(idx != ArchiveBrowserEventFileMenuNone) {
            browser->callback(idx, browser->context);
        }
    } else if(event->key == InputKeyBack) {
        browser->callback(ArchiveBrowserEventFileMenuClose, browser->context);
    }
}

static bool archive_view_input(InputEvent* event, void* context) {
    furi_assert(event);
    furi_assert(context);

    ArchiveBrowserView* browser = context;

    bool in_menu;
    bool move_fav_mode;
    bool is_loading;
    bool handled = false;
    size_t jump = 0;
    with_view_model(
        browser->view,
        ArchiveBrowserViewModel * model,
        {
            in_menu = model->menu;
            move_fav_mode = model->move_fav;
            is_loading = model->folder_loading || model->list_loading;
            if(!is_loading && !in_menu && !move_fav_mode &&
               (model->breadcrumb_selected ||
                (event->key == InputKeyLeft && event->type == InputTypeLong))) {
                const char* relative = file_breadcrumb_relative(
                    furi_string_get_cstr(model->breadcrumb_path), archive_get_default_path(model->tab_idx));
                handled = file_breadcrumb_input(
                    event, file_breadcrumb_depth(relative), &model->breadcrumb_selected, &jump);
            }
        },
        handled);
    if(is_loading) return false;
    if(handled) {
        if(jump) archive_leave_levels(browser, jump);
        return true;
    }
    if(in_menu) {
        if(event->type != InputTypeShort) {
            return true; // RETURN
        }
        archive_view_menu_input_processing(browser, event);
    } else {
        if(event->type == InputTypeShort) {
            if(event->key == InputKeyLeft || event->key == InputKeyRight) {
                if(move_fav_mode) return false;
                with_view_model(
                    browser->view,
                    ArchiveBrowserViewModel * model,
                    { model->clipboard_mode = CLIPBOARD_MODE_OFF; },
                    false);
                archive_switch_tab(browser, event->key);

            } else if(event->key == InputKeyBack) {
                if(move_fav_mode) {
                    browser->callback(ArchiveBrowserEventExitFavMove, browser->context);
                } else {
                    browser->callback(ArchiveBrowserEventExit, browser->context);
                }
            }
        }

        if((event->key == InputKeyUp || event->key == InputKeyDown) &&
           (event->type == InputTypeShort || event->type == InputTypeRepeat)) {
            with_view_model(
                browser->view,
                ArchiveBrowserViewModel * model,
                {
                    int32_t scroll_speed = 1;
                    if(model->button_held_for_ticks > 5) {
                        if(model->button_held_for_ticks % 2) {
                            scroll_speed = 0;
                        } else {
                            scroll_speed = model->button_held_for_ticks > 9 ? 4 : 2;
                        }
                    }

                    if(!model->item_cnt) {
                        model->item_idx = 0;
                    } else if(event->key == InputKeyUp) {
                        if(model->item_idx < scroll_speed) {
                            model->button_held_for_ticks = 0;
                            model->item_idx = model->item_cnt - 1;
                        } else {
                            model->item_idx =
                                ((model->item_idx - scroll_speed) + model->item_cnt) %
                                model->item_cnt;
                        }
                        // Fix for empty folders, we can't select -1 item
                        if(model->item_idx < 0) {
                            model->item_idx = 0;
                        }
                        if(is_file_list_load_required(model)) {
                            model->list_loading = true;
                            browser->callback(ArchiveBrowserEventLoadPrevItems, browser->context);
                        }
                        if(move_fav_mode) {
                            browser->callback(ArchiveBrowserEventFavMoveUp, browser->context);
                        }
                        model->scroll_counter = 0;
                        model->button_held_for_ticks += 1;
                    } else if(event->key == InputKeyDown) {
                        int32_t count = model->item_cnt;
                        if(model->item_idx + scroll_speed >= count) {
                            model->button_held_for_ticks = 0;
                            model->item_idx = 0;
                        } else {
                            model->item_idx = (model->item_idx + scroll_speed) % model->item_cnt;
                        }
                        if(is_file_list_load_required(model)) {
                            model->list_loading = true;
                            browser->callback(ArchiveBrowserEventLoadNextItems, browser->context);
                        }
                        if(move_fav_mode) {
                            browser->callback(ArchiveBrowserEventFavMoveDown, browser->context);
                        }
                        model->scroll_counter = 0;
                        model->button_held_for_ticks += 1;
                    }
                },
                false);
            archive_update_offset(browser);
        }

        if(event->key == InputKeyOk) {
            ArchiveFile_t* selected = archive_get_current_file(browser);

            if(selected) {
                bool favorites = archive_get_tab(browser) == ArchiveTabFavorites;
                bool folder = selected->type == ArchiveFileTypeFolder;

                if(event->type == InputTypeShort) {
                    if(favorites) {
                        if(move_fav_mode) {
                            browser->callback(ArchiveBrowserEventSaveFavMove, browser->context);
                        } else {
                            browser->callback(ArchiveBrowserEventFileMenuRun, browser->context);
                        }
                    } else if(folder) {
                        browser->callback(ArchiveBrowserEventEnterDir, browser->context);
                    } else {
                        browser->callback(ArchiveBrowserEventFileMenuOpen, browser->context);
                    }
                } else if(event->type == InputTypeLong) {
                    if(move_fav_mode) {
                        browser->callback(ArchiveBrowserEventSaveFavMove, browser->context);
                    } else if(folder || favorites) {
                        browser->callback(ArchiveBrowserEventFileMenuOpen, browser->context);
                    }
                }
            } else if(event->type == InputTypeLong) {
                browser->callback(ArchiveBrowserEventFileMenuOpen, browser->context);
            }
        }
    }

    if(event->type == InputTypeRelease) {
        with_view_model(
            browser->view,
            ArchiveBrowserViewModel * model,
            { model->button_held_for_ticks = 0; },
            true);
    }

    return true;
}

static void browser_scroll_timer(void* context) {
    furi_assert(context);
    ArchiveBrowserView* browser = context;
    with_view_model(
        browser->view, ArchiveBrowserViewModel * model, { model->scroll_counter++; }, true);
}

static void browser_view_enter(void* context) {
    furi_assert(context);
    ArchiveBrowserView* browser = context;
    with_view_model(
        browser->view, ArchiveBrowserViewModel * model, { model->scroll_counter = 0; }, true);
    furi_timer_start(browser->scroll_timer, SCROLL_INTERVAL);
}

static void browser_view_exit(void* context) {
    furi_assert(context);
    ArchiveBrowserView* browser = context;
    furi_timer_stop(browser->scroll_timer);
}

ArchiveBrowserView* browser_alloc(void) {
    ArchiveBrowserView* browser = malloc(sizeof(ArchiveBrowserView));
    browser->view = view_alloc();
    view_allocate_model(browser->view, ViewModelTypeLocking, sizeof(ArchiveBrowserViewModel));
    view_set_context(browser->view, browser);
    view_set_draw_callback(browser->view, archive_view_render);
    view_set_input_callback(browser->view, archive_view_input);
    view_set_enter_callback(browser->view, browser_view_enter);
    view_set_exit_callback(browser->view, browser_view_exit);

    browser->scroll_timer = furi_timer_alloc(browser_scroll_timer, FuriTimerTypePeriodic, browser);

    browser->path = furi_string_alloc_set(archive_get_default_path(TAB_DEFAULT));

    with_view_model(
        browser->view,
        ArchiveBrowserViewModel * model,
        {
            files_array_init(model->files);
            model->menu_count = 0;
            model->tab_idx = TAB_DEFAULT;
            model->breadcrumb_path = furi_string_alloc_set(browser->path);
            model->clipboard_mode = CLIPBOARD_MODE_OFF;
        },
        true);

    return browser;
}

void browser_free(ArchiveBrowserView* browser) {
    furi_assert(browser);

    furi_timer_free(browser->scroll_timer);

    if(browser->worker_running) {
        file_browser_worker_free(browser->worker);
    }

    with_view_model(
        browser->view,
        ArchiveBrowserViewModel * model,
        {
            files_array_clear(model->files);
            furi_string_free(model->breadcrumb_path);
        },
        false);

    furi_string_free(browser->path);

    view_free(browser->view);
    free(browser);
}

void archive_browser_clipboard_set_mode(ArchiveBrowserView* browser, uint8_t mode) {
    furi_assert(browser);

    with_view_model(
        browser->view, ArchiveBrowserViewModel * model, { model->clipboard_mode = mode; }, true);
}

void archive_browser_clipboard_reset(ArchiveBrowserView* browser) {
    furi_assert(browser);

    with_view_model(
        browser->view,
        ArchiveBrowserViewModel * model,
        { model->clipboard_mode = CLIPBOARD_MODE_OFF; },
        true);
}
