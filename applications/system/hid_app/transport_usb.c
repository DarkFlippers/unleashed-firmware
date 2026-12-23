#include "hid.h"

#ifndef HID_TRANSPORT_USB
#error "HID_TRANSPORT_USB must be defined"
#endif

bool hid_hal_keyboard_press(Hid* instance, uint16_t event) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_kb_press(event));
}

bool hid_hal_keyboard_release(Hid* instance, uint16_t event) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_kb_release(event));
}

bool hid_hal_keyboard_release_all(Hid* instance) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_kb_release_all());
}

bool hid_hal_consumer_key_press(Hid* instance, uint16_t event) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_consumer_key_press(event));
}

bool hid_hal_consumer_key_release(Hid* instance, uint16_t event) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_consumer_key_release(event));
}

bool hid_hal_consumer_key_release_all(Hid* instance) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_consumer_key_release_all());
}

bool hid_hal_mouse_move(Hid* instance, int8_t dx, int8_t dy) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_mouse_move(dx, dy));
}

bool hid_hal_mouse_scroll(Hid* instance, int8_t delta) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_mouse_scroll(delta));
}

bool hid_hal_mouse_press(Hid* instance, uint16_t event) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_mouse_press(event));
}

bool hid_hal_mouse_release(Hid* instance, uint16_t event) {
    furi_assert(instance);
    return hid_report_result(instance, furi_hal_hid_mouse_release(event));
}

bool hid_hal_mouse_release_all(Hid* instance) {
    furi_assert(instance);
    bool left = furi_hal_hid_mouse_release(HID_MOUSE_BTN_LEFT);
    bool right = furi_hal_hid_mouse_release(HID_MOUSE_BTN_RIGHT);
    return hid_report_result(instance, left && right);
}
