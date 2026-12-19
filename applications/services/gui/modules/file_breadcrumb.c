#include "file_breadcrumb_i.h"

#include <string.h>
#include <storage/storage.h>

static bool breadcrumb_in_scope(const char* path, const char* scope, size_t len) {
    return strncmp(path, scope, len) == 0 && (path[len] == '/' || path[len] == '\0');
}

const char* file_breadcrumb_relative(const char* path, const char* scope) {
    if(path[0] != '/' || !path[1]) return NULL;
    if(scope) {
        size_t len = strlen(scope);
        return breadcrumb_in_scope(path, scope, len) ? path + len : NULL;
    }
    const char* slash = strchr(path + 1, '/');
    return slash ? slash : path + strlen(path);
}

size_t file_breadcrumb_depth(const char* relative) {
    size_t depth = 0;
    if(relative) {
        for(const char* p = relative; *p; ++p) {
            if(*p == '/' && p[1] && p[1] != '/') ++depth;
        }
    }
    return depth;
}

// Starting at a pathname boundary, return the previous non-empty component.
static const char* breadcrumb_prev(const char* root, const char** end) {
    const char* p = *end;
    while(p > root && p[-1] == '/') --p;
    *end = p;
    while(p > root && p[-1] != '/') --p;
    return p;
}

size_t file_breadcrumb_parent_offset(const char* path, const char* scope, size_t* levels) {
    const char* root = file_breadcrumb_relative(path, scope);
    const char* end = path + strlen(path);
    size_t walked = 0;
    if(root) {
        while(walked < *levels && end > root) {
            const char* begin = breadcrumb_prev(root, &end);
            if(end == root) break;
            end = begin;
            while(end > root && end[-1] == '/') --end;
            ++walked;
        }
    }
    *levels = walked;
    return end - path;
}

static const char* breadcrumb_root(const char* path, const char* label) {
    if(label) return label;
    if(breadcrumb_in_scope(path, STORAGE_EXT_PATH_PREFIX, sizeof(STORAGE_EXT_PATH_PREFIX) - 1))
        return "SD";
    if(breadcrumb_in_scope(path, STORAGE_INT_PATH_PREFIX, sizeof(STORAGE_INT_PATH_PREFIX) - 1))
        return "Internal";
    if(breadcrumb_in_scope(path, STORAGE_APP_DATA_PATH_PREFIX, sizeof(STORAGE_APP_DATA_PATH_PREFIX) - 1))
        return "Data";
    if(breadcrumb_in_scope(path, STORAGE_APP_ASSETS_PATH_PREFIX, sizeof(STORAGE_APP_ASSETS_PATH_PREFIX) - 1))
        return "Assets";
    return "Files";
}

static void breadcrumb_draw_name(
    Canvas* canvas, uint8_t x, uint8_t y, uint8_t width, const char* begin, const char* end) {
    char name[80];
    // Copy complete UTF-8 code points. Name buffers are independent of FAT path length.
    if(end - begin >= (ptrdiff_t)sizeof(name)) {
        end = begin + sizeof(name) - 1;
        while((*end & 0xC0) == 0x80) --end;
    }
    size_t len = end - begin;
    memcpy(name, begin, len);
    name[len] = '\0';
    if((*end && *end != '/') || canvas_string_width(canvas, name) > width) {
        size_t dots = canvas_string_width(canvas, "...");
        size_t limit = width > dots ? width - dots : 0;
        while(len && canvas_string_width(canvas, name) > limit) {
            do { --len; } while(len && (name[len] & 0xC0) == 0x80);
            name[len] = '\0';
        }
        if(width >= dots) canvas_draw_str(canvas, x + canvas_string_width(canvas, name), y, "...");
    }
    canvas_draw_str(canvas, x, y, name);
}

void file_breadcrumb_draw(
    Canvas* canvas, const char* path, const char* scope, const char* label, uint8_t right) {
    const char* tail = file_breadcrumb_relative(path, scope);
    if(!tail && scope) {
        label = NULL;
        tail = file_breadcrumb_relative(path, NULL);
    }
    const char* root = breadcrumb_root(path, label);
    char line[80];
    size_t n = strlen(root);
    memcpy(line, root, n);
    const char* p = tail;
    while(p && *p) {
        while(*p == '/') ++p;
        if(!*p) break;
        size_t len = strcspn(p, "/");
        if(n + 3 + len >= sizeof(line)) break;
        memcpy(line + n, " > ", 3);
        memcpy(line + n + 3, p, len);
        n += 3 + len;
        p += len;
    }
    line[n] = '\0';
    canvas_set_color(canvas, ColorBlack);
    canvas_set_font(canvas, FontSecondary);
    if(tail && (*p || canvas_string_width(canvas, line) > right - 2U)) {
        const char* end = tail + strlen(tail);
        const char* last = breadcrumb_prev(tail, &end);
        canvas_draw_str(canvas, 2, 10, root);
        uint8_t x = 2 + canvas_string_width(canvas, root);
        if(last < end) {
            const char* sep = last == tail + 1 ? " > " : " > ... ";
            canvas_draw_str(canvas, x, 10, sep);
            x += canvas_string_width(canvas, sep);
            if(x < right) breadcrumb_draw_name(canvas, x, 10, right - x, last, end);
        }
    } else {
        canvas_draw_str(canvas, 2, 10, line);
    }
    canvas_draw_line(canvas, 0, 13, canvas_width(canvas) - 1, 13);
}

void file_breadcrumb_draw_chooser(
    Canvas* canvas, const char* path, const char* scope, const char* label, size_t selected) {
    const char* tail = file_breadcrumb_relative(path, scope);
    size_t depth = file_breadcrumb_depth(tail);
    if(!selected || !depth) return;
    size_t high = selected + 2 < depth ? selected + 2 : depth;
    if(high < 4) high = depth < 4 ? depth : 4;
    size_t low = high > 4 ? high - 3 : 1;
    const char* root = breadcrumb_root(path, label);
    const char* p = tail + strlen(tail);
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 2, 10, "Go to folder");
    if(depth > 4) canvas_draw_str(canvas, 92, 10, "^ / v");
    canvas_draw_line(canvas, 0, 13, canvas_width(canvas) - 1, 13);
    for(size_t step = 1; step <= high; ++step) {
        const char* end = p;
        p = breadcrumb_prev(tail, &end);
        if(step < low) continue;
        end = p;
        const char* start = breadcrumb_prev(tail, &end);
        if(step == depth) {
            start = root;
            end = root + strlen(root);
        }
        uint8_t y = 15 + (high - step) * 12;
        canvas_set_color(canvas, ColorBlack);
        if(step == selected) {
            canvas_draw_box(canvas, 0, y, canvas_width(canvas), 12);
            canvas_set_color(canvas, ColorWhite);
        }
        breadcrumb_draw_name(canvas, 4, y + 9, canvas_width(canvas) - 8, start, end);
    }
    canvas_set_color(canvas, ColorBlack);
}

bool file_breadcrumb_input(InputEvent* event, size_t depth, size_t* selected, size_t* jump) {
    if(!*selected) {
        if(depth && event->key == InputKeyLeft && event->type == InputTypeLong) {
            *selected = 1;
            return true;
        }
        return false;
    }
    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        if(event->key == InputKeyUp && *selected < depth) ++*selected;
        if(event->key == InputKeyDown && *selected > 1) --*selected;
    }
    if(event->type == InputTypeShort) {
        if(event->key == InputKeyOk) *jump = *selected;
        if(event->key == InputKeyOk || event->key == InputKeyBack) *selected = 0;
    }
    return true;
}
