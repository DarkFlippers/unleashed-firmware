#include "js_key.h"

#include <furi_hal_bus.h>
#include <furi_hal_resources.h>
#include <furi_hal_speaker.h>
#include <nfc/nfc_device.h>
#include <nfc/nfc_listener.h>
#include <nfc/nfc_poller.h>
#include <nfc/protocols/felica/felica_poller.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_poller.h>
#include <nfc/protocols/mf_classic/mf_classic_poller.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight_poller.h>
#include <toolbox/hex.h>

#define JS_NFC_HARDWARE \
    (JsHardwareTim1 | JsHardwareTim2 | JsHardwareRfid | JsHardwareSpi | JsHardwareExti2)

#define JS_NFC_DETECT_PAUSE_MS    50
#define JS_NFC_SETTLE_MS          200
#define JS_NFC_ANSWER_TIMEOUT_MS  1000
#define JS_NFC_FELICA_TIMEOUT_MS  10000
#define JS_NFC_SPEAKER_TIMEOUT_MS 1000

#define JS_NFC_READ_ANSWERED JS_KEY_EVENT(0)
#define JS_NFC_READ_DONE     JS_KEY_EVENT(1)
#define JS_NFC_READ_FAILED   JS_KEY_EVENT(2)

typedef struct {
    NfcDevice* card; //<! The held card, its protocol is invalid if there is none

    NfcPoller* poller;
    volatile uint32_t events;
    const MfClassicKey* keys;
    size_t keys_count;
    size_t keys_tried; //<! Counts through key A and key B of all sectors for every key
    MfUltralightType type; //<! Type of the last NTAG or Ultralight that was read
    size_t pages_read; //<! Where that read ended

    Nfc* nfc; //<! Only valid while reading or emulating
    NfcListener* listener; //<! NULL if nothing is emulated
} JsNfc;

static bool js_nfc_check_card(struct mjs* mjs, const JsNfc* nfc) {
    return js_key_check(mjs, nfc_device_get_protocol(nfc->card) != NfcProtocolInvalid);
}

/** Blocks or pages of the card, 0 if `getBlock` does not support it */
static size_t js_nfc_get_blocks_count(const NfcDevice* card) {
    const NfcProtocol protocol = nfc_device_get_protocol(card);
    if(protocol == NfcProtocolMfClassic) {
        const MfClassicData* data = nfc_device_get_data(card, protocol);
        return mf_classic_get_total_block_num(data->type);
    } else if(protocol == NfcProtocolMfUltralight) {
        const MfUltralightData* data = nfc_device_get_data(card, protocol);
        return data->pages_total;
    }
    return 0;
}

/** `undefined` if no card is held */
static mjs_val_t js_nfc_make_card(struct mjs* mjs, const JsNfc* nfc) {
    const NfcProtocol protocol = nfc_device_get_protocol(nfc->card);
    if(protocol == NfcProtocolInvalid) return MJS_UNDEFINED;

    size_t uid_len;
    const uint8_t* uid = nfc_device_get_uid(nfc->card, &uid_len);

    mjs_val_t card = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, card) {
        JS_FIELD("protocol", mjs_mk_string(mjs, nfc_device_get_protocol_name(protocol), ~0, true));
        JS_FIELD(
            "name",
            mjs_mk_string(mjs, nfc_device_get_name(nfc->card, NfcDeviceNameTypeFull), ~0, true));
        JS_FIELD("uid", mjs_mk_array_buf(mjs, (char*)uid, uid_len));
        JS_FIELD("blocks", mjs_mk_number(mjs, js_nfc_get_blocks_count(nfc->card)));
    }
    return card;
}

static NfcCommand js_nfc_read_end(JsNfc* nfc, bool done) {
    nfc->events |= done ? JS_NFC_READ_DONE : JS_NFC_READ_FAILED;
    return NfcCommandStop;
}

static NfcCommand js_nfc_iso14443_3a_callback(NfcGenericEvent event, void* context) {
    const Iso14443_3aPollerEvent* iso14443_3a_event = event.event_data;
    return js_nfc_read_end(context, iso14443_3a_event->type == Iso14443_3aPollerEventTypeReady);
}

static NfcCommand js_nfc_iso14443_4a_callback(NfcGenericEvent event, void* context) {
    const Iso14443_4aPollerEvent* iso14443_4a_event = event.event_data;
    return js_nfc_read_end(context, iso14443_4a_event->type == Iso14443_4aPollerEventTypeReady);
}

static NfcCommand js_nfc_mf_ultralight_callback(NfcGenericEvent event, void* context) {
    JsNfc* nfc = context;
    const MfUltralightPollerEvent* mfu_event = event.event_data;

    if(mfu_event->type == MfUltralightPollerEventTypeRequestMode) {
        nfc->events |= JS_NFC_READ_ANSWERED;
        mfu_event->data->poller_mode = MfUltralightPollerModeRead;
    } else if(mfu_event->type == MfUltralightPollerEventTypeAuthRequest) {
        mfu_event->data->auth_context.skip_auth = true;
    } else if(mfu_event->type == MfUltralightPollerEventTypeReadSuccess) {
        return js_nfc_read_end(nfc, true);
    } else if(mfu_event->type == MfUltralightPollerEventTypeReadFailed) {
        return js_nfc_read_end(nfc, false);
    }
    return NfcCommandContinue;
}

static NfcCommand js_nfc_felica_callback(NfcGenericEvent event, void* context) {
    JsNfc* nfc = context;
    const FelicaPollerEvent* felica_event = event.event_data;

    if(felica_event->type == FelicaPollerEventTypeRequestAuthContext) {
        nfc->events |= JS_NFC_READ_ANSWERED;
        felica_event->data->auth_context->skip_auth = true;
        return NfcCommandContinue;
    }
    return js_nfc_read_end(nfc, felica_event->type != FelicaPollerEventTypeError);
}

static void
    js_nfc_provide_next_key(JsNfc* nfc, MfClassicPollerEventDataReadSectorRequest* request) {
    const MfClassicData* data = nfc_poller_get_data(nfc->poller);
    const size_t slots = mf_classic_get_total_sectors_num(data->type) * 2; // Key A and key B

    request->key_provided = false;
    for(; !request->key_provided; nfc->keys_tried++) {
        const size_t key_num = nfc->keys_tried / slots;
        if(key_num > nfc->keys_count) break;

        const size_t slot = nfc->keys_tried % slots;
        request->sector_num = slot / 2;
        request->key_type = (slot % 2) ? MfClassicKeyTypeB : MfClassicKeyTypeA;
        const bool found = mf_classic_is_key_found(data, request->sector_num, request->key_type);
        if(key_num < nfc->keys_count) {
            request->key = nfc->keys[key_num];
            request->key_provided = !found;
        } else if(found && !mf_classic_is_sector_read(data, request->sector_num)) {
            // The found keys come last once more: the poller does not repeat a failed block
            request->key = mf_classic_get_key(data, request->sector_num, request->key_type);
            request->key_provided = true;
        }
    }
}

static NfcCommand js_nfc_mf_classic_callback(NfcGenericEvent event, void* context) {
    JsNfc* nfc = context;
    const MfClassicPollerEvent* mfc_event = event.event_data;

    if(mfc_event->type == MfClassicPollerEventTypeRequestMode) {
        nfc->events |= JS_NFC_READ_ANSWERED;
        mfc_event->data->poller_mode.mode = MfClassicPollerModeRead;
        nfc->keys_tried = 0;
    } else if(mfc_event->type == MfClassicPollerEventTypeRequestReadSector) {
        js_nfc_provide_next_key(nfc, &mfc_event->data->read_sector_request_data);
    } else if(mfc_event->type == MfClassicPollerEventTypeSuccess) {
        return js_nfc_read_end(nfc, true);
    } else if(
        mfc_event->type == MfClassicPollerEventTypeFail ||
        mfc_event->type == MfClassicPollerEventTypeCardLost) {
        return js_nfc_read_end(nfc, false);
    }
    return NfcCommandContinue;
}

static bool js_nfc_is_present(Nfc* nfc, NfcProtocol protocol) {
    NfcPoller* poller = nfc_poller_alloc(nfc, protocol);
    const bool present = nfc_poller_detect(poller);
    nfc_poller_free(poller);
    return present;
}

/** `NfcProtocolInvalid` if there is no card */
static NfcProtocol js_nfc_detect(struct mjs* mjs, Nfc* nfc) {
    static const NfcProtocol iso14443_3a_children[] = {
        NfcProtocolMfClassic,
        NfcProtocolMfUltralight,
        NfcProtocolIso14443_4a,
    };

    if(js_nfc_is_present(nfc, NfcProtocolIso14443_3a)) {
        // At the edge of the field a card may answer this command, but not the next ones
        if(js_delay_with_flags(mjs, JS_NFC_SETTLE_MS)) return NfcProtocolInvalid;
        // Asked twice: one lost answer must not end in a card with only the UID
        for(size_t i = 0; i < COUNT_OF(iso14443_3a_children) * 2; i++) {
            const NfcProtocol child = iso14443_3a_children[i % COUNT_OF(iso14443_3a_children)];
            if(js_nfc_is_present(nfc, child)) return child;
        }
        return NfcProtocolIso14443_3a;
    }
    return js_nfc_is_present(nfc, NfcProtocolFelica) ? NfcProtocolFelica : NfcProtocolInvalid;
}

/** To the poller, a lost answer is a password or an older type: trust these if they come twice */
static bool js_nfc_check_pages_read(JsNfc* nfc) {
    const MfUltralightData* data = nfc_poller_get_data(nfc->poller);
    const bool same = data->type == nfc->type && data->pages_read == nfc->pages_read;
    nfc->type = data->type;
    nfc->pages_read = data->pages_read;
    if(same) return true;

    // Older types do not answer to GET_VERSION
    if(!data->version.vendor_id) return false;
    if(data->pages_read == data->pages_total) return true;

    // The poller sets AUTH0 to the page where it stopped, but not if it only drops the last two
    MfUltralightConfigPages* config = NULL;
    return data->pages_read == data->pages_total - 2 &&
           mf_ultralight_get_config_page(data, &config) &&
           config->auth0 != (uint8_t)data->pages_read;
}

static bool js_nfc_read_card(struct mjs* mjs, JsNfc* nfc, NfcProtocol protocol, uint32_t timeout) {
    static const NfcGenericCallback callbacks[NfcProtocolNum] = {
        [NfcProtocolIso14443_3a] = js_nfc_iso14443_3a_callback,
        [NfcProtocolIso14443_4a] = js_nfc_iso14443_4a_callback,
        [NfcProtocolMfUltralight] = js_nfc_mf_ultralight_callback,
        [NfcProtocolMfClassic] = js_nfc_mf_classic_callback,
        [NfcProtocolFelica] = js_nfc_felica_callback,
    };

    // Some pollers wait without a word for a card that was taken away, and read
    // the next one as if it were of the same type
    if(protocol == NfcProtocolFelica) timeout = MIN(timeout, (uint32_t)JS_NFC_FELICA_TIMEOUT_MS);
    const uint32_t answer_timeout = MIN(timeout, (uint32_t)JS_NFC_ANSWER_TIMEOUT_MS);

    nfc->poller = nfc_poller_alloc(nfc->nfc, protocol);
    nfc->events = 0;
    nfc_poller_start(nfc->poller, callbacks[protocol], nfc);
    js_key_wait(mjs, &nfc->events, UINT32_MAX, answer_timeout);
    if(nfc->events) {
        js_key_wait(mjs, &nfc->events, JS_NFC_READ_DONE | JS_NFC_READ_FAILED, timeout);
    }
    nfc_poller_stop(nfc->poller);

    bool done = nfc->events & JS_NFC_READ_DONE;
    if(done && protocol == NfcProtocolMfUltralight) {
        done = js_nfc_check_pages_read(nfc);
    } else if(done && protocol == NfcProtocolFelica) {
        // The poller also reports success if the card was taken away halfway
        done = js_nfc_is_present(nfc->nfc, protocol);
    }
    if(done) nfc_device_set_data(nfc->card, protocol, nfc_poller_get_data(nfc->poller));
    nfc_poller_free(nfc->poller);
    return done;
}

/** @returns `false` with the JS error set if an item is not a key */
static bool js_nfc_parse_keys(struct mjs* mjs, mjs_val_t value, MfClassicKey* keys, size_t count) {
    for(size_t i = 0; i < count; i++) {
        mjs_val_t item = mjs_array_get(mjs, value, i);
        const char* hex = mjs_get_cstring(mjs, &item);
        if(!hex || strlen(hex) != sizeof(MfClassicKey) * 2 ||
           !hex_chars_to_uint8(hex, keys[i].data)) {
            JS_ERROR_AND_RETURN_VAL(
                mjs, MJS_BAD_ARGS_ERROR, false, "Keys must be strings of 12 hex digits");
        }
    }
    return true;
}

static void js_nfc_read(struct mjs* mjs) {
    static const MfClassicKey default_keys[] = {
        {{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
        {{0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5}},
        {{0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7}},
    };
    static const JsValueDeclaration js_nfc_read_arg_list[] = {
        JS_KEY_TIMEOUT_ARG,
        JS_VALUE_SIMPLE(JsValueTypeAny),
    };
    static const JsValueArguments js_nfc_read_args = JS_VALUE_ARGS(js_nfc_read_arg_list);

    int32_t timeout_arg;
    mjs_val_t keys_arg;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_nfc_read_args, &timeout_arg, &keys_arg);

    JsNfc* nfc = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JS_NFC_HARDWARE)) return;

    MfClassicKey* own_keys = NULL;
    if(mjs_is_undefined(keys_arg)) {
        nfc->keys = default_keys;
        nfc->keys_count = COUNT_OF(default_keys);
    } else if(mjs_is_array(keys_arg)) {
        nfc->keys_count = mjs_array_length(mjs, keys_arg);
        if(nfc->keys_count) own_keys = malloc(nfc->keys_count * sizeof(MfClassicKey));
        nfc->keys = own_keys;
        if(!js_nfc_parse_keys(mjs, keys_arg, own_keys, nfc->keys_count)) {
            free(own_keys);
            return;
        }
    } else {
        JS_ERROR_AND_RETURN(mjs, MJS_BAD_ARGS_ERROR, "Keys must be an array");
    }

    nfc_device_clear(nfc->card);
    nfc->pages_read = 0;

    const uint32_t timeout = timeout_arg;
    const uint32_t start = furi_get_tick();
    nfc->nfc = nfc_alloc();
    while(true) {
        const NfcProtocol protocol = js_nfc_detect(mjs, nfc->nfc);
        const uint32_t elapsed = furi_get_tick() - start;
        if(elapsed >= timeout) break;
        if(protocol != NfcProtocolInvalid &&
           js_nfc_read_card(mjs, nfc, protocol, timeout - elapsed)) {
            break;
        }
        if(js_delay_with_flags(mjs, JS_NFC_DETECT_PAUSE_MS)) break;
    }
    nfc_free(nfc->nfc);
    free(own_keys);

    mjs_return(mjs, js_nfc_make_card(mjs, nfc));
}

static void js_nfc_get_block(struct mjs* mjs) {
    static const JsValueDeclaration js_nfc_get_block_arg_list[] = {
        JS_VALUE_SIMPLE(JsValueTypeInt32),
    };
    static const JsValueArguments js_nfc_get_block_args = JS_VALUE_ARGS(js_nfc_get_block_arg_list);

    int32_t num;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_nfc_get_block_args, &num);

    const JsNfc* nfc = JS_GET_CONTEXT(mjs);
    if(!js_nfc_check_card(mjs, nfc)) return;

    const NfcProtocol protocol = nfc_device_get_protocol(nfc->card);
    mjs_val_t block = MJS_UNDEFINED;
    if(num < 0 || (size_t)num >= js_nfc_get_blocks_count(nfc->card)) {
        // The card has no such block
    } else if(protocol == NfcProtocolMfClassic) {
        const MfClassicData* data = nfc_device_get_data(nfc->card, protocol);
        if(mf_classic_is_block_read(data, num)) {
            block = mjs_mk_array_buf(mjs, (char*)data->block[num].data, MF_CLASSIC_BLOCK_SIZE);
        }
    } else {
        const MfUltralightData* data = nfc_device_get_data(nfc->card, protocol);
        if(num < data->pages_read) {
            block = mjs_mk_array_buf(mjs, (char*)data->page[num].data, MF_ULTRALIGHT_PAGE_SIZE);
        }
    }
    mjs_return(mjs, block);
}

/** The protocol to emulate a card with: a parent one only answers with the UID */
static NfcProtocol js_nfc_get_listener_protocol(NfcProtocol protocol) {
    // Without MIFARE Plus: its listener needs the data of a card in SL3
    static const bool has_listener[NfcProtocolNum] = {
        [NfcProtocolIso14443_3a] = true,
        [NfcProtocolIso14443_4a] = true,
        [NfcProtocolIso15693_3] = true,
        [NfcProtocolFelica] = true,
        [NfcProtocolMfUltralight] = true,
        [NfcProtocolMfClassic] = true,
        [NfcProtocolSlix] = true,
        [NfcProtocolType4Tag] = true,
        [NfcProtocolTexkom] = true,
    };

    while(protocol != NfcProtocolInvalid && !has_listener[protocol]) {
        protocol = nfc_protocol_get_parent(protocol);
    }
    return protocol;
}

/** ISO15693 emulation runs on the timer of the speaker: a sound would crash the device */
static bool js_nfc_uses_speaker_timer(NfcProtocol protocol) {
    return protocol == NfcProtocolIso15693_3 || protocol == NfcProtocolSlix;
}

static void js_nfc_emulate(struct mjs* mjs) {
    JsNfc* nfc = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JS_NFC_HARDWARE | JsHardwareRadio)) return;
    if(!js_nfc_check_card(mjs, nfc)) return;

    const NfcProtocol protocol = js_nfc_get_listener_protocol(nfc_device_get_protocol(nfc->card));
    if(protocol == NfcProtocolInvalid) {
        JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, "This card cannot be emulated");
    }

    if(js_nfc_uses_speaker_timer(protocol)) {
        if(!furi_hal_speaker_acquire(JS_NFC_SPEAKER_TIMEOUT_MS)) {
            JS_ERROR_AND_RETURN(mjs, MJS_INTERNAL_ERROR, "The speaker is in use");
        }
        // Held to keep sounds out, but the listener switches the timer on itself
        furi_hal_gpio_init(&gpio_speaker, GpioModeAnalog, GpioPullDown, GpioSpeedLow);
        furi_hal_bus_disable(FuriHalBusTIM16);
    }

    nfc->nfc = nfc_alloc();
    nfc->listener =
        nfc_listener_alloc(nfc->nfc, protocol, nfc_device_get_data(nfc->card, protocol));
    nfc_listener_start(nfc->listener, NULL, NULL);
    js_hardware_set(mjs, JS_NFC_HARDWARE, "call nfc.stop() first");

    mjs_return(mjs, MJS_UNDEFINED);
}

static void js_nfc_stop_emulation(JsNfc* nfc) {
    nfc_listener_stop(nfc->listener);

    const NfcProtocol protocol = nfc_listener_get_protocol(nfc->listener);
    // The reader may have written to the card, unless it only got the UID
    if(protocol == nfc_device_get_protocol(nfc->card)) {
        nfc_device_set_data(nfc->card, protocol, nfc_listener_get_data(nfc->listener, protocol));
    }

    nfc_listener_free(nfc->listener);
    nfc->listener = NULL;
    nfc_free(nfc->nfc);

    if(js_nfc_uses_speaker_timer(protocol)) {
        furi_hal_bus_enable(FuriHalBusTIM16);
        furi_hal_speaker_release();
    }
}

static void js_nfc_stop(struct mjs* mjs) {
    mjs_return(mjs, MJS_UNDEFINED);

    JsNfc* nfc = JS_GET_CONTEXT(mjs);
    if(!nfc->listener) return;

    js_nfc_stop_emulation(nfc);
    js_hardware_set(mjs, JS_NFC_HARDWARE, NULL);
}

static void js_nfc_load(struct mjs* mjs) {
    const char* path;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_key_path_args, &path);

    JsNfc* nfc = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JsHardwareRfid)) return;

    if(!nfc_device_load(nfc->card, path)) nfc_device_clear(nfc->card);
    mjs_return(mjs, js_nfc_make_card(mjs, nfc));
}

static void js_nfc_save(struct mjs* mjs) {
    const char* path;
    JS_VALUE_PARSE_ARGS_OR_RETURN(mjs, &js_key_path_args, &path);

    JsNfc* nfc = JS_GET_CONTEXT(mjs);
    if(!js_hardware_check(mjs, JsHardwareRfid)) return;
    if(!js_nfc_check_card(mjs, nfc)) return;

    mjs_return(mjs, mjs_mk_boolean(mjs, nfc_device_save(nfc->card, path)));
}

static void* js_nfc_create(struct mjs* mjs, mjs_val_t* object, JsModules* modules) {
    UNUSED(modules);
    JsNfc* nfc = malloc(sizeof(JsNfc));
    nfc->card = nfc_device_alloc();

    mjs_val_t nfc_obj = mjs_mk_object(mjs);
    JS_ASSIGN_MULTI(mjs, nfc_obj) {
        JS_FIELD(INST_PROP_NAME, mjs_mk_foreign(mjs, nfc));
        JS_FIELD("read", MJS_MK_FN(js_nfc_read));
        JS_FIELD("getBlock", MJS_MK_FN(js_nfc_get_block));
        JS_FIELD("emulate", MJS_MK_FN(js_nfc_emulate));
        JS_FIELD("stop", MJS_MK_FN(js_nfc_stop));
        JS_FIELD("load", MJS_MK_FN(js_nfc_load));
        JS_FIELD("save", MJS_MK_FN(js_nfc_save));
    }
    *object = nfc_obj;
    return nfc;
}

static void js_nfc_destroy(void* inst) {
    JsNfc* nfc = inst;
    if(nfc->listener) js_nfc_stop_emulation(nfc);
    nfc_device_free(nfc->card);
    free(nfc);
}

static const JsModuleDescriptor js_nfc_desc = {
    "nfc",
    js_nfc_create,
    js_nfc_destroy,
    NULL,
};

static const FlipperAppPluginDescriptor plugin_descriptor = {
    .appid = PLUGIN_APP_ID,
    .ep_api_version = PLUGIN_API_VERSION,
    .entry_point = &js_nfc_desc,
};

const FlipperAppPluginDescriptor* js_nfc_ep(void) {
    return &plugin_descriptor;
}
