#pragma once

#include <gui/canvas.h>
#include <input/input.h>

// A supplied scope is an exact component boundary, not just a string prefix.
const char* file_breadcrumb_relative(const char* path, const char* scope);
size_t file_breadcrumb_depth(const char* relative);
size_t file_breadcrumb_parent_offset(const char* path, const char* scope, size_t* levels);
void file_breadcrumb_draw(
    Canvas* canvas, const char* path, const char* scope, const char* label, uint8_t right);
void file_breadcrumb_draw_chooser(
    Canvas* canvas, const char* path, const char* scope, const char* label, size_t selected);
bool file_breadcrumb_input(InputEvent* event, size_t depth, size_t* selected, size_t* jump);
