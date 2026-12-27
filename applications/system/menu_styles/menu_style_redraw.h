/**
 * @file menu_style_redraw.h
 * Delayed redraw for menu styles that play an animation. Include from one file per plugin.
 */
#pragma once

#include <furi.h>
#include <gui/gui.h>

static struct {
    FuriTimer* timer;
    Gui* gui;
    ViewPort* view_port;
} menu_style_redraw;

// gui_update() is not exported, moving a hidden view port to the front asks for the same redraw
static void menu_style_redraw_timer_callback(void* context) {
    UNUSED(context);
    if(!menu_style_redraw.view_port) {
        menu_style_redraw.gui = furi_record_open(RECORD_GUI);
        menu_style_redraw.view_port = view_port_alloc();
        view_port_enabled_set(menu_style_redraw.view_port, false);
        gui_add_view_port(menu_style_redraw.gui, menu_style_redraw.view_port, GuiLayerDesktop);
    }
    gui_view_port_send_to_front(menu_style_redraw.gui, menu_style_redraw.view_port);
}

/** Redraw the menu once, after `ticks`. Call from the draw callback. */
static void menu_style_redraw_after(uint32_t ticks) {
    if(!menu_style_redraw.timer) {
        menu_style_redraw.timer =
            furi_timer_alloc(menu_style_redraw_timer_callback, FuriTimerTypeOnce, NULL);
    }
    furi_timer_start(menu_style_redraw.timer, ticks);
}

// Runs when the plugin is unloaded: by then the menu no longer draws with it
static __attribute__((destructor)) void menu_style_redraw_free(void) {
    // Waits for a running callback, so nothing touches the view port after this
    if(menu_style_redraw.timer) furi_timer_free(menu_style_redraw.timer);
    if(menu_style_redraw.view_port) {
        gui_remove_view_port(menu_style_redraw.gui, menu_style_redraw.view_port);
        view_port_free(menu_style_redraw.view_port);
        furi_record_close(RECORD_GUI);
    }
}
