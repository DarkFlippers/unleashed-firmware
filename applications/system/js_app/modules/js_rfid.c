#include "js_key.h"
#include <lfrfid/lfrfid_dict_file.h>
#include <lfrfid/lfrfid_settings.h>
#include <lfrfid/lfrfid_worker.h>

#define JS_RFID_READ_HARDWARE    (JsHardwareTim1 | JsHardwareTim2 | JsHardwareRfid)
#define JS_RFID_EMULATE_HARDWARE (JsHardwareTim2 | JsHardwareDma2Ch1 | JsHardwareRfid)

typedef struct {
    ProtocolDict* dict;
    LFRFIDWorker* worker;
    ProtocolId protocol; //<! Protocol of the held key, its data is in `dict`
    volatile uint32_t events;
    bool emulating;
} JsRfid;

/** `undefined` if no key is held */
static mjs_val_t js_rfid_make_key(struct mjs* mjs, JsRfid* rfid) {
    if(rfid->protocol == PROTOCOL_NO) return MJS_UNDEFINED;

    const size_t size = protocol_dict_get_data_size(rfid->dict, rfid->protocol);
    uint8_t* data = malloc(size);
    protocol_dict_get_data(rfid->dict, rfid->protocol, data, size);
    FuriString* info = furi_string_alloc();
    protocol_dict_render_data(rfid->dict, info, rfid->protocol);

    mjs_val_t key = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, key) {
        JS_FIELD(
            "protocol",
            mjs_mk_string(mjs, protocol_dict_get_name(rfid->dict, rfid->protocol), ~0, true));
        JS_FIELD("data", mjs_mk_array_buf(mjs, (char*)data, size));
        JS_FIELD("info", mjs_mk_string(mjs, furi_string_get_cstr(info), ~0, true));
    }

    furi_string_free(info);
    free(data);
    return key;
}

static void js_rfid_worker_stop(JsRfid* rfid) {
    // lfrfid_worker_stop() does not wait, and a worker that is still busy must not be started
    // again, so the thread is ended after each job
    lfrfid_worker_stop(rfid->worker);
    lfrfid_worker_stop_thread(rfid->worker);
}

static void
    js_rfid_read_callback(LFRFIDWorkerReadResult result, ProtocolId protocol, void* context) {
    JsRfid* rfid = context;
    if(result == LFRFIDWorkerReadDone) rfid->protocol = protocol;
    rfid->events |= JS_KEY_EVENT(result);
}

static void js_rfid_read(struct mjs* mjs) {
    static const JsValueEnumVariant js_rfid_mode_variants[] = {
        {"auto", LFRFIDWorkerReadTypeAuto},
        {"ask", LFRFIDWorkerReadTypeASKOnly},
        {"psk", LFRFIDWorkerReadTypePSKOnly},
        {"ask134", LFRFIDWorkerReadTypeASK134},
    };
    static const JsValueDeclaration js_rfid_read_arg_list[] = {
        JS_KEY_TIMEOUT_ARG,
        JS_VALUE_ENUM_W_DEFAULT(
            LFRFIDWorkerReadType, js_rfid_mode_variants, LFRFIDWorkerReadTypeAuto),
    };
    static const JsValueArguments js_rfid_read_args = JS_VALUE_ARGS(js_rfid_read_arg_list);

    int32_t timeout;
    LFRFIDWorkerReadType mode;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_rfid_read_args, &timeout, &mode);

    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JS_RFID_READ_HARDWARE)) return;

    // The decoders work in the same memory as the held key
    rfid->protocol = PROTOCOL_NO;

    rfid->events = 0;
    lfrfid_worker_start_thread(rfid->worker);
    lfrfid_worker_read_start(rfid->worker, mode, js_rfid_read_callback, rfid);
    js_key_wait(mjs, &rfid->events, JS_KEY_EVENT(LFRFIDWorkerReadDone), timeout);
    js_rfid_worker_stop(rfid);

    mjs_return(mjs, js_rfid_make_key(mjs, rfid));
}

static void js_rfid_write_callback(LFRFIDWorkerWriteResult result, void* context) {
    JsRfid* rfid = context;
    rfid->events |= JS_KEY_EVENT(result);
}

static void js_rfid_write(struct mjs* mjs) {
    static const JsValueDeclaration js_rfid_write_arg_list[] = {JS_KEY_TIMEOUT_ARG};
    static const JsValueArguments js_rfid_write_args = JS_VALUE_ARGS(js_rfid_write_arg_list);

    int32_t timeout;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_rfid_write_args, &timeout);

    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JS_RFID_READ_HARDWARE)) return;
    if(!js_key_check(mjs, rfid->protocol != PROTOCOL_NO)) return;

    // The worker reads each tag back over the held key
    const size_t size = protocol_dict_get_data_size(rfid->dict, rfid->protocol);
    uint8_t* data = malloc(size);
    protocol_dict_get_data(rfid->dict, rfid->protocol, data, size);

    rfid->events = 0;
    lfrfid_worker_set_write_targets(rfid->worker, lfrfid_settings_get_write_targets());
    lfrfid_worker_start_thread(rfid->worker);
    lfrfid_worker_write_start(
        rfid->worker, (LFRFIDProtocol)rfid->protocol, js_rfid_write_callback, rfid);
    js_key_wait(
        mjs,
        &rfid->events,
        JS_KEY_EVENT(LFRFIDWorkerWriteOK) |
            JS_KEY_EVENT(LFRFIDWorkerWriteProtocolCannotBeWritten) |
            JS_KEY_EVENT(LFRFIDWorkerWriteNoEnabledTarget),
        timeout);
    js_rfid_worker_stop(rfid);

    protocol_dict_set_data(rfid->dict, rfid->protocol, data, size);
    free(data);

    if(rfid->events & JS_KEY_EVENT(LFRFIDWorkerWriteProtocolCannotBeWritten)) {
        JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, "This protocol cannot be written");
    }
    if(rfid->events & JS_KEY_EVENT(LFRFIDWorkerWriteNoEnabledTarget)) {
        JS_ERROR_AND_RETURN(
            mjs,
            MJS_INTERNAL_ERROR,
            "Enable a chip for this key in RFID > Settings > Write Chips");
    }
    mjs_return(mjs, mjs_mk_boolean(mjs, rfid->events & JS_KEY_EVENT(LFRFIDWorkerWriteOK)));
}

static void js_rfid_emulate(struct mjs* mjs) {
    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JS_RFID_EMULATE_HARDWARE)) return;
    if(!js_key_check(mjs, rfid->protocol != PROTOCOL_NO)) return;

    lfrfid_worker_start_thread(rfid->worker);
    lfrfid_worker_emulate_start(rfid->worker, (LFRFIDProtocol)rfid->protocol);
    rfid->emulating = true;
    js_hardware_set(mjs, JS_RFID_EMULATE_HARDWARE, "rfid.stop()");

    mjs_return(mjs, MJS_UNDEFINED);
}

static void js_rfid_stop(struct mjs* mjs) {
    mjs_return(mjs, MJS_UNDEFINED);

    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!rfid->emulating) return;

    js_rfid_worker_stop(rfid);
    rfid->emulating = false;
    js_hardware_set(mjs, JS_RFID_EMULATE_HARDWARE, NULL);
}

static const JsValueDeclaration js_rfid_path_arg_list[] = {JS_VALUE_SIMPLE(JsValueTypeString)};
static const JsValueArguments js_rfid_path_args = JS_VALUE_ARGS(js_rfid_path_arg_list);

static void js_rfid_load(struct mjs* mjs) {
    const char* path;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_rfid_path_args, &path);

    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JsHardwareRfid)) return;

    rfid->protocol = lfrfid_dict_file_load(rfid->dict, path);
    mjs_return(mjs, js_rfid_make_key(mjs, rfid));
}

static void js_rfid_save(struct mjs* mjs) {
    const char* path;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_rfid_path_args, &path);

    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JsHardwareRfid)) return;
    if(!js_key_check(mjs, rfid->protocol != PROTOCOL_NO)) return;

    const bool saved = lfrfid_dict_file_save(rfid->dict, rfid->protocol, path);
    mjs_return(mjs, mjs_mk_boolean(mjs, saved));
}

static void js_rfid_set_key(struct mjs* mjs) {
    static const JsValueDeclaration js_rfid_set_key_arg_list[] = {
        JS_VALUE_SIMPLE(JsValueTypeString),
        JS_VALUE_SIMPLE(JsValueTypeAny),
    };
    static const JsValueArguments js_rfid_set_key_args = JS_VALUE_ARGS(js_rfid_set_key_arg_list);

    const char* name;
    mjs_val_t value;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_rfid_set_key_args, &name, &value);

    JsRfid* rfid = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JsHardwareRfid)) return;

    const ProtocolId protocol = protocol_dict_get_protocol_by_name(rfid->dict, name);
    if(protocol == PROTOCOL_NO) {
        JS_ERROR_AND_RETURN(mjs, MJS_BAD_ARGS_ERROR, "Unknown protocol \"%s\"", name);
    }

    const size_t size = protocol_dict_get_data_size(rfid->dict, protocol);
    uint8_t* data = malloc(size);
    if(js_key_parse_data(mjs, value, data, size)) {
        protocol_dict_set_data(rfid->dict, protocol, data, size);
        rfid->protocol = protocol;
        mjs_return(mjs, js_rfid_make_key(mjs, rfid));
    }
    free(data);
}

static void* js_rfid_create(struct mjs* mjs, mjs_val_t* object, JsModules* modules) {
    UNUSED(modules);
    JsRfid* rfid = malloc(sizeof(JsRfid));
    rfid->dict = protocol_dict_alloc(lfrfid_protocols, LFRFIDProtocolMax);
    rfid->worker = lfrfid_worker_alloc(rfid->dict);
    rfid->protocol = PROTOCOL_NO;

    mjs_val_t rfid_obj = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, rfid_obj) {
        JS_FIELD(INST_PROP_NAME, mjs_mk_foreign(mjs, rfid));
        JS_FIELD("read", MJS_MK_FN(js_rfid_read));
        JS_FIELD("write", MJS_MK_FN(js_rfid_write));
        JS_FIELD("emulate", MJS_MK_FN(js_rfid_emulate));
        JS_FIELD("stop", MJS_MK_FN(js_rfid_stop));
        JS_FIELD("load", MJS_MK_FN(js_rfid_load));
        JS_FIELD("save", MJS_MK_FN(js_rfid_save));
        JS_FIELD("setKey", MJS_MK_FN(js_rfid_set_key));
    }
    *object = rfid_obj;
    return rfid;
}

static void js_rfid_destroy(void* inst) {
    JsRfid* rfid = inst;
    if(rfid->emulating) js_rfid_worker_stop(rfid);
    lfrfid_worker_free(rfid->worker);
    protocol_dict_free(rfid->dict);
    free(rfid);
}

static const JsModuleDescriptor js_rfid_desc = {
    "rfid",
    js_rfid_create,
    js_rfid_destroy,
    NULL,
};

static const FlipperAppPluginDescriptor plugin_descriptor = {
    .appid = PLUGIN_APP_ID,
    .ep_api_version = PLUGIN_API_VERSION,
    .entry_point = &js_rfid_desc,
};

const FlipperAppPluginDescriptor* js_rfid_ep(void) {
    return &plugin_descriptor;
}
