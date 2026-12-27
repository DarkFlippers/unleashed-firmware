#include "nfc_trace.h"
#include "trace/nfc_trace_plugin.h"

#include <furi.h>
#include <flipper_application/plugins/plugin_manager.h>
#include <loader/firmware_api/firmware_api.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define TAG "NfcTrace"

#define NFC_TRACE_PLUGIN_PATH      APP_ASSETS_PATH("plugins/nfc_trace.fal")
#define NFC_TRACE_SETTINGS_PATH    EXT_PATH("nfc/.debug.settings")
#define NFC_TRACE_SETTINGS_MAGIC   (0x54)
#define NFC_TRACE_SETTINGS_VERSION (1)

typedef struct {
    uint8_t mode;
} NfcTraceSettings;

struct NfcTrace {
    PluginManager* plugin_manager;
    const NfcTracePlugin* plugin;
    NfcTraceWriter* writer;
};

NfcTraceMode nfc_trace_mode_load(void) {
    // Most users never set it: a missing file must not log a load error
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const bool exists = storage_file_exists(storage, NFC_TRACE_SETTINGS_PATH);
    furi_record_close(RECORD_STORAGE);

    NfcTraceSettings settings = {};
    if(!exists || !saved_struct_load(
                      NFC_TRACE_SETTINGS_PATH,
                      &settings,
                      sizeof(settings),
                      NFC_TRACE_SETTINGS_MAGIC,
                      NFC_TRACE_SETTINGS_VERSION)) {
        return NfcTraceModeOff;
    }
    // 2 was a separate mode that kept the reader's parity
    return settings.mode ? NfcTraceModeOn : NfcTraceModeOff;
}

bool nfc_trace_mode_save(NfcTraceMode mode) {
    furi_check(mode < NfcTraceModeNum);
    const NfcTraceSettings settings = {.mode = mode};
    return saved_struct_save(
        NFC_TRACE_SETTINGS_PATH,
        &settings,
        sizeof(settings),
        NFC_TRACE_SETTINGS_MAGIC,
        NFC_TRACE_SETTINGS_VERSION);
}

NfcTrace* nfc_trace_start(Nfc* nfc, const NfcDevice* device) {
    furi_check(device);

    // Checked before loading the plugin, which would otherwise come off the SD card for nothing
    const NfcProtocol protocol = nfc_device_get_protocol(device);
    if(!nfc_trace_pm3_type(protocol)) {
        FURI_LOG_I(TAG, "No PM3 decoder for %s", nfc_device_get_protocol_name(protocol));
        return NULL;
    }

    // Firmware API only: the plugin must not depend on the app's own symbols
    PluginManager* plugin_manager = plugin_manager_alloc(
        NFC_TRACE_PLUGIN_APP_ID, NFC_TRACE_PLUGIN_API_VERSION, firmware_api_interface);
    const PluginManagerError error =
        plugin_manager_load_single(plugin_manager, NFC_TRACE_PLUGIN_PATH);
    if(error != PluginManagerErrorNone) {
        FURI_LOG_E(TAG, "Failed to load %s (error %d)", NFC_TRACE_PLUGIN_PATH, error);
        plugin_manager_free(plugin_manager);
        return NULL;
    }

    const NfcTracePlugin* plugin = plugin_manager_get_ep(plugin_manager, 0);
    NfcTraceWriter* writer = plugin->alloc(nfc, device);
    if(!writer) {
        plugin_manager_free(plugin_manager);
        return NULL;
    }

    NfcTrace* instance = malloc(sizeof(NfcTrace));
    instance->plugin_manager = plugin_manager;
    instance->plugin = plugin;
    instance->writer = writer;
    return instance;
}

uint32_t nfc_trace_stop(NfcTrace* instance) {
    furi_check(instance);

    // free() clears the callback and joins the writer thread, both plugin code, before the unload
    const uint32_t lost = instance->plugin->free(instance->writer);
    plugin_manager_free(instance->plugin_manager);
    free(instance);
    return lost;
}
