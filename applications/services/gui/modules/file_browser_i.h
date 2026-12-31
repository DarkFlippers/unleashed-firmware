#pragma once
#include "file_browser.h"

// App listings use a shared script icon, and categories stay inside their start directory.
void file_browser_set_app_mode(FileBrowser* browser, bool category, const char* builtin_item);

// Shared LCD selection frame; row origin differs between the picker and Archive.
void file_browser_draw_row_frame(Canvas* canvas, uint8_t x, uint8_t y, bool scrollbar);
