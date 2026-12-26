#include "js_key.h"
#include <ibutton/ibutton_settings.h>
#include <ibutton/ibutton_worker.h>

typedef struct {
    JsKey base;
    iButtonProtocols* protocols;
    iButtonWorker* worker;
    iButtonKey* key;
} JsIbutton;

// Reading has one result only, and writing never runs at the same time
#define JS_IBUTTON_READ_DONE JS_KEY_EVENT(0)

static bool js_ibutton_has_key(const JsIbutton* ibutton) {
    return ibutton_key_get_protocol_id(ibutton->key) != iButtonProtocolIdInvalid;
}

/** `undefined` if no key is held */
static mjs_val_t js_ibutton_make_key(struct mjs* mjs, JsIbutton* ibutton) {
    if(!js_ibutton_has_key(ibutton)) return MJS_UNDEFINED;

    const char* protocol =
        ibutton_protocols_get_name(ibutton->protocols, ibutton_key_get_protocol_id(ibutton->key));
    iButtonEditableData data;
    ibutton_protocols_get_editable_data(ibutton->protocols, ibutton->key, &data);
    const bool valid = ibutton_protocols_is_valid(ibutton->protocols, ibutton->key);

    mjs_val_t key = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, key) {
        JS_FIELD("protocol", mjs_mk_string(mjs, protocol, ~0, true));
        JS_FIELD("data", mjs_mk_array_buf(mjs, (char*)data.ptr, data.size));
        JS_FIELD("valid", mjs_mk_boolean(mjs, valid));
    }
    return key;
}

static void js_ibutton_read_callback(void* context) {
    JsIbutton* ibutton = context;
    furi_event_flag_set(ibutton->base.events, JS_IBUTTON_READ_DONE);
}

static const JsValueDeclaration js_ibutton_timeout_arg_list[] = {JS_KEY_TIMEOUT_ARG};
static const JsValueArguments js_ibutton_timeout_args = JS_VALUE_ARGS(js_ibutton_timeout_arg_list);

static void js_ibutton_read(struct mjs* mjs) {
    int32_t timeout;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_ibutton_timeout_args, &timeout);

    JsIbutton* ibutton = JS_GET_CONTEXT(mjs);
    if(!js_key_check_idle(mjs, ibutton->base.modules)) return;

    ibutton_key_reset(ibutton->key);
    furi_event_flag_clear(ibutton->base.events, JS_KEY_ALL_EVENTS);
    ibutton_worker_read_set_callback(ibutton->worker, js_ibutton_read_callback, ibutton);
    ibutton_worker_read_start(ibutton->worker, ibutton->key);
    js_key_wait(mjs, &ibutton->base, JS_IBUTTON_READ_DONE, timeout);
    ibutton_worker_stop(ibutton->worker);

    mjs_return(mjs, js_ibutton_make_key(mjs, ibutton));
}

static void js_ibutton_write_callback(void* context, iButtonWorkerWriteResult result) {
    JsIbutton* ibutton = context;
    furi_event_flag_set(ibutton->base.events, JS_KEY_EVENT(result));
}

static void js_ibutton_write_common(struct mjs* mjs, bool copy) {
    int32_t timeout;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_ibutton_timeout_args, &timeout);

    JsIbutton* ibutton = JS_GET_CONTEXT(mjs);
    if(!js_key_check_idle(mjs, ibutton->base.modules)) return;
    if(!js_ibutton_has_key(ibutton)) {
        JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, JS_KEY_NONE_ERROR);
    }

    furi_event_flag_clear(ibutton->base.events, JS_KEY_ALL_EVENTS);
    ibutton_worker_write_set_callback(ibutton->worker, js_ibutton_write_callback, ibutton);
    if(copy) {
        // The worker does not check this itself
        const uint32_t features = ibutton_protocols_get_features(
            ibutton->protocols, ibutton_key_get_protocol_id(ibutton->key));
        if(!(features & iButtonProtocolFeatureWriteCopy)) {
            JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, "This key cannot be copied, use write()");
        }
        ibutton_worker_write_copy_start(ibutton->worker, ibutton->key);
    } else {
        ibutton_worker_set_write_targets(ibutton->worker, ibutton_settings_get_write_targets());
        ibutton_worker_write_id_start(ibutton->worker, ibutton->key);
    }

    const uint32_t written = JS_KEY_EVENT(iButtonWorkerWriteOK) |
                             JS_KEY_EVENT(iButtonWorkerWriteSameKey);
    js_key_wait(
        mjs,
        &ibutton->base,
        written | JS_KEY_EVENT(iButtonWorkerWriteCannotWrite) |
            JS_KEY_EVENT(iButtonWorkerWriteNoEnabledTarget),
        timeout);
    ibutton_worker_stop(ibutton->worker);

    const uint32_t events = furi_event_flag_get(ibutton->base.events);
    if(events & JS_KEY_EVENT(iButtonWorkerWriteCannotWrite)) {
        JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, "This key cannot be written to a blank");
    }
    if(events & JS_KEY_EVENT(iButtonWorkerWriteNoEnabledTarget)) {
        JS_ERROR_AND_RETURN(
            mjs,
            MJS_INTERNAL_ERROR,
            "Every blank that can hold this key is disabled in iButton > Settings > Write Blanks");
    }
    mjs_return(mjs, mjs_mk_boolean(mjs, events & written));
}

static void js_ibutton_write(struct mjs* mjs) {
    js_ibutton_write_common(mjs, false);
}

static void js_ibutton_write_copy(struct mjs* mjs) {
    js_ibutton_write_common(mjs, true);
}

static void js_ibutton_emulate(struct mjs* mjs) {
    JsIbutton* ibutton = JS_GET_CONTEXT(mjs);
    if(!js_key_check_idle(mjs, ibutton->base.modules)) return;
    if(!js_ibutton_has_key(ibutton)) {
        JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, JS_KEY_NONE_ERROR);
    }

    ibutton_worker_emulate_start(ibutton->worker, ibutton->key);
    ibutton->base.emulating = true;

    mjs_return(mjs, MJS_UNDEFINED);
}

static void js_ibutton_emulate_stop(JsIbutton* ibutton) {
    if(!ibutton->base.emulating) return;

    ibutton_worker_stop(ibutton->worker);
    ibutton->base.emulating = false;
}

static void js_ibutton_stop(struct mjs* mjs) {
    js_ibutton_emulate_stop(JS_GET_CONTEXT(mjs));
    mjs_return(mjs, MJS_UNDEFINED);
}

static const JsValueDeclaration js_ibutton_path_arg_list[] = {JS_VALUE_SIMPLE(JsValueTypeString)};
static const JsValueArguments js_ibutton_path_args = JS_VALUE_ARGS(js_ibutton_path_arg_list);

static void js_ibutton_load(struct mjs* mjs) {
    const char* path;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_ibutton_path_args, &path);

    JsIbutton* ibutton = JS_GET_CONTEXT(mjs);
    if(!js_key_check_idle(mjs, ibutton->base.modules)) return;

    // A file that fails halfway leaves its protocol without the data
    ibutton_key_reset(ibutton->key);
    if(!ibutton_protocols_load(ibutton->protocols, ibutton->key, path)) {
        ibutton_key_reset(ibutton->key);
    }
    mjs_return(mjs, js_ibutton_make_key(mjs, ibutton));
}

static void js_ibutton_save(struct mjs* mjs) {
    const char* path;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_ibutton_path_args, &path);

    JsIbutton* ibutton = JS_GET_CONTEXT(mjs);
    if(!js_key_check_idle(mjs, ibutton->base.modules)) return;
    if(!js_ibutton_has_key(ibutton)) {
        JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, JS_KEY_NONE_ERROR);
    }

    const bool saved = ibutton_protocols_save(ibutton->protocols, ibutton->key, path);
    mjs_return(mjs, mjs_mk_boolean(mjs, saved));
}

static void js_ibutton_set_key(struct mjs* mjs) {
    static const JsValueDeclaration js_ibutton_set_key_arg_list[] = {
        JS_VALUE_SIMPLE(JsValueTypeString),
        JS_VALUE_SIMPLE(JsValueTypeAny),
    };
    static const JsValueArguments js_ibutton_set_key_args =
        JS_VALUE_ARGS(js_ibutton_set_key_arg_list);

    const char* name;
    mjs_val_t value;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_ibutton_set_key_args, &name, &value);

    JsIbutton* ibutton = JS_GET_CONTEXT(mjs);
    if(!js_key_check_idle(mjs, ibutton->base.modules)) return;

    const iButtonProtocolId id = ibutton_protocols_get_id_by_name(ibutton->protocols, name);
    if(id == iButtonProtocolIdInvalid) {
        JS_ERROR_AND_RETURN(mjs, MJS_BAD_ARGS_ERROR, "Unknown protocol \"%s\"", name);
    }

    // Reset first, so the memory of the key held before does not end up in this one
    ibutton_key_reset(ibutton->key);
    ibutton_key_set_protocol_id(ibutton->key, id);
    iButtonEditableData data;
    ibutton_protocols_get_editable_data(ibutton->protocols, ibutton->key, &data);
    if(!js_key_parse_data(mjs, value, data.ptr, data.size)) {
        ibutton_key_reset(ibutton->key);
        return;
    }

    mjs_return(mjs, js_ibutton_make_key(mjs, ibutton));
}

static void* js_ibutton_create(struct mjs* mjs, mjs_val_t* object, JsModules* modules) {
    JsIbutton* ibutton = malloc(sizeof(JsIbutton));
    js_key_init(&ibutton->base, modules);
    ibutton->protocols = ibutton_protocols_alloc();
    ibutton->worker = ibutton_worker_alloc(ibutton->protocols);
    ibutton->key = ibutton_key_alloc(ibutton_protocols_get_max_data_size(ibutton->protocols));
    ibutton_worker_start_thread(ibutton->worker);

    mjs_val_t ibutton_obj = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, ibutton_obj) {
        JS_FIELD(INST_PROP_NAME, mjs_mk_foreign(mjs, ibutton));
        JS_FIELD("read", MJS_MK_FN(js_ibutton_read));
        JS_FIELD("write", MJS_MK_FN(js_ibutton_write));
        JS_FIELD("writeCopy", MJS_MK_FN(js_ibutton_write_copy));
        JS_FIELD("emulate", MJS_MK_FN(js_ibutton_emulate));
        JS_FIELD("stop", MJS_MK_FN(js_ibutton_stop));
        JS_FIELD("load", MJS_MK_FN(js_ibutton_load));
        JS_FIELD("save", MJS_MK_FN(js_ibutton_save));
        JS_FIELD("setKey", MJS_MK_FN(js_ibutton_set_key));
    }
    *object = ibutton_obj;
    return ibutton;
}

static void js_ibutton_destroy(void* inst) {
    JsIbutton* ibutton = inst;
    js_ibutton_emulate_stop(ibutton);
    ibutton_worker_stop_thread(ibutton->worker);
    ibutton_worker_free(ibutton->worker);
    ibutton_key_free(ibutton->key);
    ibutton_protocols_free(ibutton->protocols);
    js_key_deinit(&ibutton->base);
    free(ibutton);
}

static const JsModuleDescriptor js_ibutton_desc = {
    "ibutton",
    js_ibutton_create,
    js_ibutton_destroy,
    NULL,
};

static const FlipperAppPluginDescriptor plugin_descriptor = {
    .appid = PLUGIN_APP_ID,
    .ep_api_version = PLUGIN_API_VERSION,
    .entry_point = &js_ibutton_desc,
};

const FlipperAppPluginDescriptor* js_ibutton_ep(void) {
    return &plugin_descriptor;
}
