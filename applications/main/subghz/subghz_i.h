#pragma once

#include "helpers/subghz_types.h"
#include "helpers/subghz_gen_info.h"
#include <lib/subghz/types.h>
#include "subghz.h"
#include "views/receiver.h"
#include "views/receiver_info.h"
#include "views/transmitter.h"
#include "views/subghz_read_raw.h"

#include <gui/gui.h>
#include <assets_icons.h>
#include <dialogs/dialogs.h>
#include <gui/scene_manager.h>
#include <notification/notification_messages.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/popup.h>
#include <gui/modules/text_input.h>
#include <gui/modules/byte_input.h>
#include <gui/modules/wheel_input.h>
#include <gui/modules/widget.h>

#include <subghz/scenes/subghz_scene.h>
#include <lib/subghz/subghz_worker.h>
#include <lib/subghz/subghz_file_encoder_worker.h>
#include <lib/subghz/subghz_setting.h>
#include <lib/subghz/receiver.h>
#include <lib/subghz/transmitter.h>
#include <lib/subghz/subghz_ignore_list.h>

#include "subghz_history.h"
#include "subghz_last_settings.h"

#include <gui/modules/variable_item_list.h>
#include <lib/toolbox/path.h>

#include "rpc/rpc_app.h"

#include "helpers/subghz_threshold_rssi.h"

#include "helpers/subghz_txrx.h"
#include "helpers/subghz_add_manually_plugin.h"
#include "helpers/subghz_frequency_analyzer_plugin.h"
#include "helpers/subghz_scene_plugin.h"

#include <flipper_application/plugins/composite_resolver.h>
#include <flipper_application/plugins/plugin_manager.h>

#define SUBGHZ_MAX_LEN_NAME      64
#define SUBGHZ_EXT_PRESET_NAME   true
#define SUBGHZ_RAW_THRESHOLD_MIN (-90.0f)
#define SUBGHZ_MEASURE_LOADING   false

struct SubGhz {
    Gui* gui;
    NotificationApp* notifications;

    SubGhzTxRx* txrx;

    SceneManager* scene_manager;
    ViewDispatcher* view_dispatcher;

    Submenu* submenu;
    Popup* popup;
    TextInput* text_input;
    ByteInput* byte_input;
    Widget* widget;
    DialogsApp* dialogs;
    FuriString* file_path;
    FuriString* file_path_tmp;
    char file_name_tmp[SUBGHZ_MAX_LEN_NAME];
    SubGhzNotificationState state_notifications;

    SubGhzViewReceiver* subghz_receiver;
    SubGhzViewTransmitter* subghz_transmitter;
    VariableItemList* variable_item_list;

    SubGhzReadRAW* subghz_read_raw;
    bool raw_send_only;

    bool save_datetime_set;
    DateTime save_datetime;

    SubGhzLastSettings* last_settings;

    SubGhzProtocolFlag filter;
    SubGhzIgnoreList* ignore_list;
    FuriString* error_str;
    SubGhzLock lock;

    GenInfo* gen_info;

    SubGhzFileEncoderWorker* decode_raw_file_worker_encoder;

    SubGhzThresholdRssi* threshold_rssi;
    SubGhzRxKeyState rx_key_state;
    SubGhzHistory* history;

    // Whether the history had room, as of the last time the status bar was drawn. The
    // answer moves with the heap, so re-asking it somewhere else gives a different one and
    // the LED ends up saying the opposite of the bar. Decided once, read everywhere
    bool history_full;

    // Feature plugins, mapped on demand: the analyzer and the scene plugins while their scene
    // is current, Add Manually until the start scene is reached again. The resolver they share is
    // refcounted rather than owned by whichever loaded first.
    CompositeApiResolver* api_resolver;
    uint8_t api_resolver_refs;
    PluginManager* freq_analyzer_plugin_manager;
    const SubGhzFrequencyAnalyzerPlugin* freq_analyzer_plugin;
    PluginManager* add_manually_plugin_manager;
    const SubGhzAddManuallyPlugin* add_manually_plugin;
    PluginManager* scene_plugin_manager;
    const SubGhzScenePlugin* scene_plugin;

    uint16_t idx_menu_chosen;
    SubGhzLoadTypeFile load_type_file;
    uint8_t tx_power;
    void* rpc_ctx;

    // The feature plugins are loaded from the SD card and read this struct. A field added here or
    // in a hole moves nothing, any other change needs a new SUBGHZ_FEATURE_PLUGIN_API_VERSION

    // The read list is written from two threads: by the radio worker, in the receive
    // callback, and by the GUI. This serialises them, and idx_menu_chosen with the list it
    // indexes. Never hold it across anything that stops RX: stopping joins the worker
    // thread, and that thread may be waiting for this very mutex. Nor while the receiver view is
    // being left, its exit callback takes it
    FuriMutex* history_mutex;
    // Set when Read opens Info, Config or the ignore list at the signal idx_menu_chosen, until
    // Read shows its signals again or the start menu drops them. Send, Save and the question
    // about ignoring act on that one, so while this is set it is never dropped to make room, and
    // idx_menu_chosen follows it instead of following the list's cursor
    bool history_item_open;
    // The last save by the ignore list plugin failed: do not add the file to the list in memory,
    // and save again
    bool ignore_list_unsaved;
    WheelInput* wheel_input;
    SubGhzViewReceiverInfo* subghz_receiver_info;
};

#ifdef __cplusplus
extern "C" {
#endif

void subghz_blink_start(SubGhz* subghz);
void subghz_blink_stop(SubGhz* subghz);

bool subghz_tx_start(SubGhz* subghz, FlipperFormat* flipper_format);
void subghz_dialog_message_freq_error(SubGhz* subghz, bool only_rx);

void subghz_dialog_message_no_memory(SubGhz* subghz);

bool subghz_key_load(SubGhz* subghz, const char* file_path, bool show_dialog);
bool subghz_get_next_name_file(SubGhz* subghz, uint8_t max_len);
bool subghz_save_protocol_to_file(
    SubGhz* subghz,
    FlipperFormat* flipper_format,
    const char* dev_file_name);
void subghz_save_to_file(void* context);
bool subghz_load_protocol_from_file(SubGhz* subghz);
bool subghz_rename_file(SubGhz* subghz);
bool subghz_file_available(SubGhz* subghz);
bool subghz_delete_file(SubGhz* subghz);
void subghz_file_name_clear(SubGhz* subghz);
bool subghz_path_is_file(FuriString* path);
SubGhzLoadTypeFile subghz_get_load_type_file(SubGhz* subghz);

void subghz_lock(SubGhz* subghz);
void subghz_unlock(SubGhz* subghz);
bool subghz_is_locked(SubGhz* subghz);

/** Sets file_path to the RAW file that is loaded
 *
 * @return false when none is */
bool subghz_scene_read_raw_update_filename(SubGhz* subghz);

/** Stops and frees Decode RAW's file worker, if there is one */
void subghz_decode_raw_worker_free(SubGhz* subghz);

void subghz_rx_key_state_set(SubGhz* subghz, SubGhzRxKeyState state);
SubGhzRxKeyState subghz_rx_key_state_get(SubGhz* subghz);

extern const NotificationSequence subghz_sequence_rx;
extern const NotificationSequence subghz_sequence_rx_locked;

#ifdef __cplusplus
}
#endif
