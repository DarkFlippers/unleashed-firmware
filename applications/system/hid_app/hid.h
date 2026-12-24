#pragma once

#include <furi.h>
#include <stdatomic.h>
#include <furi_hal_bt.h>
#include <furi_hal_usb.h>
#include <furi_hal_usb_hid.h>

#include "helpers/ble_hid_ext_profile.h"

#include <bt/bt_service/bt.h>
#include <gui/gui.h>
#include <gui/view.h>
#include <gui/view_dispatcher.h>
#include <gui/scene_manager.h>
#include <notification/notification.h>
#include <storage/storage.h>

#include <gui/modules/submenu.h>
#include <gui/modules/dialog_ex.h>
#include <gui/modules/popup.h>
#include <gui/modules/text_input.h>
#include "views/hid_keynote.h"
#include "views/hid_keyboard.h"
#include "views/hid_numpad.h"
#include "views/hid_media.h"
#include "views/hid_music_macos.h"
#include "views/hid_movie.h"
#include "views/hid_mouse.h"
#include "views/hid_mouse_clicker.h"
#include "views/hid_mouse_jiggler.h"
#include "views/hid_mouse_jiggler_stealth.h"
#include "views/hid_tiktok.h"
#include "views/hid_ptt.h"
#include "views/hid_ptt_menu.h"

#include "scenes/hid_scene.h"

#define HID_BT_KEYS_STORAGE_NAME ".bt_hid.keys"

typedef struct Hid Hid;

struct Hid {
    FuriHalBleProfileBase* ble_hid_profile;
    BleProfileHidExtParams ble_hid_cfg;
    Bt* bt;
    Gui* gui;
    NotificationApp* notifications;
    atomic_bool report_failed;
    atomic_bool report_alert_pending;
    ViewDispatcher* view_dispatcher;
    SceneManager* scene_manager;
    Submenu* submenu;
    DialogEx* dialog;
    TextInput* text_input;
    Popup* popup;
    HidKeynote* hid_keynote;
    HidKeyboard* hid_keyboard;
    HidNumpad* hid_numpad;
    HidMedia* hid_media;
    HidMusicMacos* hid_music_macos;
    HidMovie* hid_movie;
    HidMouse* hid_mouse;
    HidMouseClicker* hid_mouse_clicker;
    HidMouseJiggler* hid_mouse_jiggler;
    HidMouseJigglerStealth* hid_mouse_jiggler_stealth;
    HidTikTok* hid_tiktok;
    HidPushToTalk* hid_ptt;
    HidPushToTalkMenu* hid_ptt_menu;
};

void bt_hid_remove_pairing(Hid* app);
void bt_hid_save_cfg(Hid* app);

// Only BLE has a link to wait for, and a view model field cannot be read behind an #ifdef
// inside a with_view_model() argument list.
#ifdef HID_TRANSPORT_BLE
#define hid_model_connected(model) ((model)->connected)
#else
#define hid_model_connected(model) (true)
#endif

// Warns once per failure streak. The *_release_all() calls stay out of it: views send them on
// exit, where a failure is not something the user did.
bool hid_report_result(Hid* instance, bool success);

bool hid_hal_keyboard_press(Hid* instance, uint16_t event);
bool hid_hal_keyboard_release(Hid* instance, uint16_t event);
bool hid_hal_keyboard_release_all(Hid* instance);

bool hid_hal_consumer_key_press(Hid* instance, uint16_t event);
bool hid_hal_consumer_key_release(Hid* instance, uint16_t event);
bool hid_hal_consumer_key_release_all(Hid* instance);

bool hid_hal_mouse_move(Hid* instance, int8_t dx, int8_t dy);
bool hid_hal_mouse_scroll(Hid* instance, int8_t delta);
bool hid_hal_mouse_press(Hid* instance, uint16_t event);
bool hid_hal_mouse_release(Hid* instance, uint16_t event);
bool hid_hal_mouse_release_all(Hid* instance);
