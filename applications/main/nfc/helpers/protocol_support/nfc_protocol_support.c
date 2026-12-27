/**
 * @file nfc_protocol_support.c
 * @brief Common implementation of application-level protocol support.
 *
 * @see nfc_protocol_support_base.h
 * @see nfc_protocol_support_common.h
 */
#include "nfc_protocol_support.h"

#include "nfc/nfc_app_i.h"

#include "nfc_protocol_support_base.h"
#include "nfc_protocol_support_gui_common.h"

#include <nfc/protocols/iso14443_3a/iso14443_3a_poller.h>

#include <flipper_application/plugins/plugin_manager.h>

#define TAG "NfcProtocolSupport"

/**
 * @brief Common scene entry handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportCommonOnEnter)(NfcApp* instance);

/**
 * @brief Common scene custom event handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 * @param[in] event custom event to be handled.
 * @returns true if the event was handled, false otherwise.
 */
typedef bool (*NfcProtocolSupportCommonOnEvent)(NfcApp* instance, SceneManagerEvent event);

/**
 * @brief Common scene exit handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportCommonOnExit)(NfcApp* instance);

/**
 * @brief Structure containing common scene handler pointers.
 */
typedef struct {
    NfcProtocolSupportCommonOnEnter on_enter; /**< Pointer to the on_enter() function. */
    NfcProtocolSupportCommonOnEvent on_event; /**< Pointer to the on_event() function. */
    NfcProtocolSupportCommonOnExit on_exit; /**< Pointer to the on_exit() function. */
} NfcProtocolSupportCommonSceneBase;

static const NfcProtocolSupportCommonSceneBase nfc_protocol_support_scenes[];

/**
 * @brief Draw the explanation every scene shows when the protocol's plugin could not be loaded.
 *
 * Without it the app silently behaves as if the card had no features at all, which reads as a
 * broken card rather than as a missing plugin or an out-of-memory condition.
 */
void nfc_protocol_support_on_enter_load_failed(NfcApp* instance) {
    // Reset first: several common scenes' on_exit clear something other than the widget - the
    // menus clear the submenu, Read the popup, Save Name the text input - so without this the
    // elements pile up across entries.
    widget_reset(instance->widget);
    widget_add_icon_element(instance->widget, 83, 22, &I_WarningDolphinFlip_45x42);
    widget_add_string_element(
        instance->widget, 3, 4, AlignLeft, AlignTop, FontPrimary, "Plugin Not Loaded");
    widget_add_string_multiline_element(
        instance->widget,
        4,
        17,
        AlignLeft,
        AlignTop,
        FontSecondary,
        "Plugin file missing\nor outdated. Update\nthe firmware\nresources.");
    notification_message(instance->notifications, &sequence_error);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool nfc_protocol_support_on_event_load_failed(NfcApp* instance, SceneManagerEvent event) {
    UNUSED(instance);
    UNUSED(event);
    // Not consumed: Back falls through to the scene manager and pops the scene.
    return false;
}

#define NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED                 \
    {                                                          \
        .on_enter = nfc_protocol_support_on_enter_load_failed, \
        .on_event = nfc_protocol_support_on_event_load_failed, \
    }

const NfcProtocolSupportBase nfc_protocol_support_empty = {
    .features = NfcProtocolFeatureNone,

    .scene_info = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_more_info = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_read = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_read_menu = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_read_success = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_saved_menu = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_save_name = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_emulate = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_write = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
};

/**
 * @brief Did the plugin for this protocol fail to load?
 *
 * The fallback base can only draw the explanation screen. A common scene that sets something up
 * before delegating - a poller, a submenu - has to check first and stop at the explanation:
 * nothing would tear that down afterwards, and drawing the real screen on top of the explanation
 * is exactly the "broken card" impression it exists to avoid.
 */
static bool nfc_protocol_support_failed(const NfcProtocolSupportBase* base) {
    return base == &nfc_protocol_support_empty;
}

struct NfcProtocolSupport {
    NfcProtocol protocol;
    PluginManager* plugin_manager;
    const NfcProtocolSupportBase* base;
    /**
     * @brief How deep we currently are inside this plugin's own handlers.
     *
     * Not a count of scenes on the stack - a scene that pushed another is still inside its own
     * handler frame. What this guards is a plugin freed while its code is on the C call stack,
     * which happens if one of its handlers pushes a scene belonging to a different protocol.
     * Re-entry from further down the stack is handled instead by
     * nfc_protocol_support_extra_on_enter() reloading the right plugin.
     */
    uint8_t call_depth;
};

const char* nfc_protocol_support_plugin_names[NfcProtocolNum] = {
    [NfcProtocolIso14443_3a] = "iso14443_3a",
    [NfcProtocolIso14443_3b] = "iso14443_3b",
    [NfcProtocolIso14443_4a] = "iso14443_4a",
    [NfcProtocolIso14443_4b] = "iso14443_4b",
    [NfcProtocolIso15693_3] = "iso15693_3",
    [NfcProtocolFelica] = "felica",
    [NfcProtocolMfUltralight] = "mf_ultralight",
    [NfcProtocolMfClassic] = "mf_classic",
    [NfcProtocolMfPlus] = "mf_plus",
    [NfcProtocolMfDesfire] = "mf_desfire",
    [NfcProtocolSlix] = "slix",
    [NfcProtocolSt25tb] = "st25tb",
    [NfcProtocolNtag4xx] = "ntag4xx",
    [NfcProtocolType4Tag] = "type_4_tag",
    [NfcProtocolEmv] = "emv",
    [NfcProtocolTexkom] = "texkom",
    /* Add new protocol support plugin names here */
};

void nfc_protocol_support_alloc(NfcProtocol protocol, void* context) {
    furi_assert(context);

    NfcApp* instance = context;

    NfcProtocolSupport* protocol_support = malloc(sizeof(NfcProtocolSupport));
    protocol_support->protocol = protocol;
    protocol_support->call_depth = 0;
    protocol_support->base = NULL;

    const char* protocol_name = nfc_protocol_support_plugin_names[protocol];
    FuriString* plugin_path =
        furi_string_alloc_printf(APP_ASSETS_PATH("plugins/nfc_%s.fal"), protocol_name);
    FURI_LOG_D(TAG, "Loading %s", furi_string_get_cstr(plugin_path));

    protocol_support->plugin_manager = plugin_manager_alloc(
        NFC_PROTOCOL_SUPPORT_PLUGIN_APP_ID,
        NFC_PROTOCOL_SUPPORT_PLUGIN_API_VERSION,
        composite_api_resolver_get(instance->api_resolver));
    PluginManagerError plugin_error = PluginManagerErrorNone;
    do {
        plugin_error = plugin_manager_load_single(
            protocol_support->plugin_manager, furi_string_get_cstr(plugin_path));
        if(plugin_error != PluginManagerErrorNone) {
            break;
        }
        const NfcProtocolSupportPlugin* plugin =
            plugin_manager_get_ep(protocol_support->plugin_manager, 0);

        if(plugin->protocol != protocol) {
            break;
        }

        protocol_support->base = plugin->base;
    } while(false);
    if(!protocol_support->base) {
        // Error 0 here means the file loaded but announced the wrong protocol.
        FURI_LOG_E(
            TAG, "Failed to load %s (error %d)", furi_string_get_cstr(plugin_path), plugin_error);
        protocol_support->base = &nfc_protocol_support_empty;
        plugin_manager_free(protocol_support->plugin_manager);
        protocol_support->plugin_manager = NULL;
    }

    furi_string_free(plugin_path);

    instance->protocol_support = protocol_support;
}

void nfc_protocol_support_free(void* context) {
    furi_assert(context);

    NfcApp* instance = context;

    if(instance->protocol_support->plugin_manager) {
        plugin_manager_free(instance->protocol_support->plugin_manager);
    }
    free(instance->protocol_support);
    instance->protocol_support = NULL;
}

static const NfcProtocolSupportBase*
    nfc_protocol_support_get(NfcProtocol protocol, void* context) {
    furi_assert(context);

    NfcApp* instance = context;

    if(instance->protocol_support && instance->protocol_support->protocol != protocol) {
        if(instance->protocol_support->call_depth > 0) {
            // We are nested inside a handler belonging to the loaded plugin - a scene of protocol A
            // pushed a scene of protocol B - so freeing it now would unmap code we are going to
            // return into. Fall back to the failure screen rather than handing the caller another
            // protocol's handlers, which would furi_crash in nfc_device_get_data().
            FURI_LOG_E(TAG, "Refusing to swap plugin from inside its own handler");
            return &nfc_protocol_support_empty;
        }
        nfc_protocol_support_free(instance);
    }
    if(!instance->protocol_support) {
        nfc_protocol_support_alloc(protocol, instance);
    }

    return instance->protocol_support->base;
}

/**
 * @brief Resolve an extra scene belonging to @p protocol.
 *
 * Extra scenes are indexed per protocol, and index 0 means a different scene in every plugin, so
 * the index alone cannot be trusted: the thunk names its protocol and this checks it against what
 * is loaded. Deliberately does not consult nfc_device - an extra scene belongs to the plugin that
 * pushed it, and the card can change underneath it.
 *
 * @returns the scene, or NULL if the wrong plugin is loaded or it does not implement this index.
 */
static const NfcProtocolSupportExtraScene*
    nfc_protocol_support_extra_scene(NfcApp* instance, NfcProtocol protocol, size_t index) {
    if(instance->protocol_support == NULL) return NULL;
    if(instance->protocol_support->protocol != protocol) return NULL;

    const NfcProtocolSupportBase* base = instance->protocol_support->base;
    if(base->extra_scenes == NULL || index >= base->extra_scenes_count) return NULL;

    return &base->extra_scenes[index];
}

void nfc_protocol_support_extra_on_enter(NfcProtocol protocol, size_t index, void* context) {
    furi_assert(context);

    NfcApp* instance = context;

    // Entry is the one safe moment to (re)load: none of the plugin's code is on the call stack
    // yet. This also covers the scenes that are reachable with no card reading - Extra Actions,
    // Detect Reader from the start menu - and re-entry on Back after the card protocol changed.
    nfc_protocol_support_get(protocol, instance);

    const NfcProtocolSupportExtraScene* scene =
        nfc_protocol_support_extra_scene(instance, protocol, index);

    // A NULL on_enter is treated the same as a missing scene: leaving the screen untouched would
    // strand the user on the previous scene's view with no way to tell what happened.
    if(scene == NULL || scene->on_enter == NULL) {
        FURI_LOG_E(TAG, "No extra scene %u for protocol %u", (unsigned)index, (unsigned)protocol);
        nfc_protocol_support_on_enter_load_failed(instance);
        return;
    }

    furi_check(instance->protocol_support->call_depth < UINT8_MAX);
    instance->protocol_support->call_depth++;
    scene->on_enter(instance);
    instance->protocol_support->call_depth--;
}

bool nfc_protocol_support_extra_on_event(
    NfcProtocol protocol,
    size_t index,
    void* context,
    SceneManagerEvent event) {
    furi_assert(context);

    NfcApp* instance = context;
    const NfcProtocolSupportExtraScene* scene =
        nfc_protocol_support_extra_scene(instance, protocol, index);

    // No reload here, unlike on_enter: this can run with the plugin's own code on the call stack.
    if(scene == NULL || scene->on_event == NULL) return false;

    furi_check(instance->protocol_support->call_depth < UINT8_MAX);
    instance->protocol_support->call_depth++;
    const bool consumed = scene->on_event(instance, event);
    instance->protocol_support->call_depth--;

    return consumed;
}

void nfc_protocol_support_extra_on_exit(NfcProtocol protocol, size_t index, void* context) {
    furi_assert(context);

    NfcApp* instance = context;
    const NfcProtocolSupportExtraScene* scene =
        nfc_protocol_support_extra_scene(instance, protocol, index);

    if(scene == NULL) {
        // These handlers are where the extra scenes stop pollers, free dictionaries and stop the
        // LED, so losing one leaks. It should be unreachable - on_enter guarantees the right
        // plugin and nothing can swap it while a scene of its own is entered - so say so loudly.
        FURI_LOG_E(
            TAG,
            "Extra scene %u for protocol %u vanished before exit; teardown skipped",
            (unsigned)index,
            (unsigned)protocol);
        // The failure screen may still be up from a failed entry; leave nothing behind for the
        // next scene to draw on top of.
        widget_reset(instance->widget);
        return;
    }

    if(scene->on_exit) {
        furi_check(instance->protocol_support->call_depth < UINT8_MAX);
        instance->protocol_support->call_depth++;
        scene->on_exit(instance);
        instance->protocol_support->call_depth--;
    }
}

// Interface functions
void nfc_protocol_support_on_enter(NfcProtocolSupportScene scene, void* context) {
    furi_assert(scene < NfcProtocolSupportSceneCount);
    furi_assert(context);

    NfcApp* instance = context;
    nfc_protocol_support_scenes[scene].on_enter(instance);
}

bool nfc_protocol_support_on_event(
    NfcProtocolSupportScene scene,
    void* context,
    SceneManagerEvent event) {
    furi_assert(scene < NfcProtocolSupportSceneCount);
    furi_assert(context);

    NfcApp* instance = context;
    return nfc_protocol_support_scenes[scene].on_event(instance, event);
}

void nfc_protocol_support_on_exit(NfcProtocolSupportScene scene, void* context) {
    furi_assert(scene < NfcProtocolSupportSceneCount);
    furi_assert(context);

    NfcApp* instance = context;
    nfc_protocol_support_scenes[scene].on_exit(instance);
}

bool nfc_protocol_support_has_feature(
    NfcProtocol protocol,
    void* context,
    NfcProtocolFeature feature) {
    furi_assert(context);

    NfcApp* instance = context;
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    const uint32_t features = base->get_features ? base->get_features(instance) : base->features;
    return features & feature;
}

// Common scene handlers
// SceneInfo
static void nfc_protocol_support_scene_info_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    nfc_protocol_support_get(protocol, instance)->scene_info.on_enter(instance);

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureMoreInfo)) {
        widget_add_button_element(
            instance->widget,
            GuiButtonTypeRight,
            "More",
            nfc_protocol_support_common_widget_callback,
            instance);
    }

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool nfc_protocol_support_scene_info_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == GuiButtonTypeRight) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMoreInfo);
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        // If the card could not be parsed, return to the respective menu
        if(!scene_manager_get_scene_state(instance->scene_manager, NfcSceneSupportedCard)) {
            const uint32_t scenes[] = {NfcSceneSavedMenu, NfcSceneReadMenu};
            scene_manager_search_and_switch_to_previous_scene_one_of(
                instance->scene_manager, scenes, COUNT_OF(scenes));
            consumed = true;
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_info_on_exit(NfcApp* instance) {
    widget_reset(instance->widget);
}

// SceneMoreInfo
static void nfc_protocol_support_scene_more_info_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    nfc_protocol_support_get(protocol, instance)->scene_more_info.on_enter(instance);
}

static bool
    nfc_protocol_support_scene_more_info_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    consumed =
        nfc_protocol_support_get(protocol, instance)->scene_more_info.on_event(instance, event);

    return consumed;
}

static void nfc_protocol_support_scene_more_info_on_exit(NfcApp* instance) {
    text_box_reset(instance->text_box);
    widget_reset(instance->widget);
    furi_string_reset(instance->text_box_store);
}

// SceneRead
static void nfc_protocol_support_scene_read_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_detected_protocols_get_selected(instance->detected_protocols);
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);

    if(nfc_protocol_support_failed(base)) {
        // Stop at the explanation screen. Allocating a poller here would leave one that never
        // started, and Back would furi_check inside nfc_poller_stop().
        instance->poller = NULL;
        base->scene_read.on_enter(instance);
        return;
    }

    popup_set_header(instance->popup, "Don't move", 85, 27, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 12, 23, &A_Loading_24);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);

    instance->poller = nfc_poller_alloc(instance->nfc, protocol);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);
    //nfc_supported_cards_load_cache(instance->nfc_supported_cards);

    // Start poller with the appropriate callback
    base->scene_read.on_enter(instance);

    nfc_blink_read_start(instance);
}

static bool nfc_protocol_support_scene_read_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventPollerSuccess) {
            nfc_poller_stop(instance->poller);
            nfc_poller_free(instance->poller);
            instance->poller = NULL;
            notification_message(instance->notifications, &sequence_success);
            scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
            dolphin_deed(DolphinDeedNfcReadSuccess);
            consumed = true;
        } else if(event.event == NfcCustomEventPollerIncomplete) {
            nfc_poller_stop(instance->poller);
            nfc_poller_free(instance->poller);
            instance->poller = NULL;
            bool card_read = nfc_supported_cards_read(
                instance->nfc_supported_cards, instance->nfc_device, instance->nfc);
            if(card_read) {
                notification_message(instance->notifications, &sequence_success);
                scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
                dolphin_deed(DolphinDeedNfcReadSuccess);
                consumed = true;
            } else {
                const NfcProtocol protocol =
                    nfc_detected_protocols_get_selected(instance->detected_protocols);
                consumed = nfc_protocol_support_get(protocol, instance)
                               ->scene_read.on_event(instance, event);
            }
        } else if(event.event == NfcCustomEventPollerFailure) {
            nfc_poller_stop(instance->poller);
            nfc_poller_free(instance->poller);
            instance->poller = NULL;
            if(scene_manager_has_previous_scene(instance->scene_manager, NfcSceneDetect)) {
                scene_manager_search_and_switch_to_previous_scene(
                    instance->scene_manager, NfcSceneDetect);
            }
            consumed = true;
        } else if(event.event == NfcCustomEventCardDetected) {
            const NfcProtocol protocol =
                nfc_detected_protocols_get_selected(instance->detected_protocols);
            consumed =
                nfc_protocol_support_get(protocol, instance)->scene_read.on_event(instance, event);
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        if(instance->poller) {
            nfc_poller_stop(instance->poller);
            nfc_poller_free(instance->poller);
            instance->poller = NULL;
        }
        static const uint32_t possible_scenes[] = {NfcSceneSelectProtocol, NfcSceneStart};
        scene_manager_search_and_switch_to_previous_scene_one_of(
            instance->scene_manager, possible_scenes, COUNT_OF(possible_scenes));
        consumed = true;
    }

    return consumed;
}

static void nfc_protocol_support_scene_read_on_exit(NfcApp* instance) {
    // Still running only after loader close: every event that leaves frees it first
    if(instance->poller) {
        nfc_poller_stop(instance->poller);
        nfc_poller_free(instance->poller);
        instance->poller = NULL;
    }
    popup_reset(instance->popup);
    // This scene can show the plugin failure screen, which draws into the widget. Leave it
    // behind and the next card's success screen renders on top of "Plugin Not Loaded".
    widget_reset(instance->widget);

    nfc_blink_stop(instance);
}

// SceneReadMenu
static void nfc_protocol_support_scene_read_menu_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        base->scene_read_menu.on_enter(instance);
        return;
    }

    Submenu* submenu = instance->submenu;

    submenu_add_item(
        submenu,
        "Save",
        SubmenuIndexCommonSave,
        nfc_protocol_support_common_submenu_callback,
        instance);

    if(scene_manager_has_previous_scene(instance->scene_manager, NfcSceneGenerateInfo)) {
        submenu_add_item(
            submenu,
            "Change UID",
            SubmenuIndexCommonEdit,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateUid)) {
        submenu_add_item(
            submenu,
            "Emulate UID",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);

    } else if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateFull)) {
        submenu_add_item(
            submenu,
            "Emulate",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureWrite)) {
        submenu_add_item(
            submenu,
            "Write",
            SubmenuIndexCommonWrite,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    base->scene_read_menu.on_enter(instance);

    submenu_add_item(
        submenu,
        "Info",
        SubmenuIndexCommonInfo,
        nfc_protocol_support_common_submenu_callback,
        instance);

    submenu_set_selected_item(
        instance->submenu,
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneReadMenu));

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewMenu);
}

static bool
    nfc_protocol_support_scene_read_menu_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneReadMenu, event.event);

        if(event.event == SubmenuIndexCommonSave) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSaveName);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonInfo) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneInfo);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEmulate) {
            dolphin_deed(DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneEmulate);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonWrite) {
            dolphin_deed(DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneWrite);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEdit) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSetUid);
            consumed = true;
        } else {
            const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
            consumed = nfc_protocol_support_get(protocol, instance)
                           ->scene_read_menu.on_event(instance, event);
        }

    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneSavedMenu, 0);
    }

    return consumed;
}

// Same for read_menu and saved_menu
static void nfc_protocol_support_scene_read_saved_menu_on_exit(NfcApp* instance) {
    submenu_reset(instance->submenu);
    // Both menus show the failure screen in place of the submenu; see read_on_exit.
    widget_reset(instance->widget);
}

// SceneReadSuccess
static void nfc_protocol_support_scene_read_success_on_enter(NfcApp* instance) {
    Widget* widget = instance->widget;

    popup_set_header(instance->popup, "Parsing", 85, 27, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 12, 23, &A_Loading_24);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);

    FuriString* temp_str = furi_string_alloc();
    if(nfc_supported_cards_parse(instance->nfc_supported_cards, instance->nfc_device, temp_str)) {
        widget_add_text_scroll_element(
            instance->widget, 0, 0, 128, 52, furi_string_get_cstr(temp_str));
    } else {
        const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
        nfc_protocol_support_get(protocol, instance)->scene_read_success.on_enter(instance);
    }

    furi_string_free(temp_str);

    widget_add_button_element(
        widget, GuiButtonTypeLeft, "Retry", nfc_protocol_support_common_widget_callback, instance);
    widget_add_button_element(
        widget, GuiButtonTypeRight, "More", nfc_protocol_support_common_widget_callback, instance);

    notification_message_block(instance->notifications, &sequence_set_green_255);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool
    nfc_protocol_support_scene_read_success_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == GuiButtonTypeLeft) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneRetryConfirm);
            consumed = true;

        } else if(event.event == GuiButtonTypeRight) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneReadMenu);
            consumed = true;
        }

    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_next_scene(instance->scene_manager, NfcSceneExitConfirm);
        consumed = true;
    }

    return consumed;
}

static void nfc_protocol_support_scene_read_success_on_exit(NfcApp* instance) {
    notification_message_block(instance->notifications, &sequence_reset_green);
    // The parse popup keeps its icon after the switch away: the next icon-less popup draws it.
    popup_reset(instance->popup);
    widget_reset(instance->widget);
}

// SceneSavedMenu
static void nfc_protocol_support_scene_saved_menu_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        base->scene_saved_menu.on_enter(instance);
        return;
    }

    Submenu* submenu = instance->submenu;

    // Header submenu items
    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateUid)) {
        submenu_add_item(
            submenu,
            "Emulate UID",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);

    } else if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateFull)) {
        submenu_add_item(
            submenu,
            "Emulate",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureWrite)) {
        submenu_add_item(
            submenu,
            "Write",
            SubmenuIndexCommonWrite,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEditUid)) {
        submenu_add_item(
            submenu,
            "Edit UID",
            SubmenuIndexCommonEdit,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    // Protocol-dependent menu items
    base->scene_saved_menu.on_enter(instance);

    // Trailer submenu items
    if(nfc_has_shadow_file(instance)) {
        submenu_add_item(
            submenu,
            "Restore to Original State",
            SubmenuIndexCommonRestore,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    submenu_add_item(
        submenu,
        "Rename",
        SubmenuIndexCommonRename,
        nfc_protocol_support_common_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "Delete",
        SubmenuIndexCommonDelete,
        nfc_protocol_support_common_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "Info",
        SubmenuIndexCommonInfo,
        nfc_protocol_support_common_submenu_callback,
        instance);

    submenu_set_selected_item(
        instance->submenu,
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneSavedMenu));

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewMenu);
}

static bool
    nfc_protocol_support_scene_saved_menu_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneSavedMenu, event.event);

        if(event.event == SubmenuIndexCommonRestore) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneRestoreOriginalConfirm);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonInfo) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSupportedCard);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonRename) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSaveName);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonDelete) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneDelete);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEmulate) {
            const bool is_added =
                scene_manager_has_previous_scene(instance->scene_manager, NfcSceneSetType);
            dolphin_deed(is_added ? DolphinDeedNfcAddEmulate : DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneEmulate);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonWrite) {
            const bool is_added =
                scene_manager_has_previous_scene(instance->scene_manager, NfcSceneSetType);
            dolphin_deed(is_added ? DolphinDeedNfcAddEmulate : DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneWrite);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEdit) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSetUid);
            consumed = true;
        } else {
            const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
            consumed = nfc_protocol_support_get(protocol, instance)
                           ->scene_saved_menu.on_event(instance, event);
        }

    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneSavedMenu, 0);
    }

    return consumed;
}

// SceneSaveName

static void nfc_protocol_support_scene_save_name_on_enter(NfcApp* instance) {
    FuriString* folder_path = furi_string_alloc();
    TextInput* text_input = instance->text_input;

    bool name_is_empty = furi_string_empty(instance->file_name);
    if(name_is_empty) {
        furi_string_set(instance->file_path, NFC_APP_FOLDER);
        FuriString* prefix = furi_string_alloc();
        furi_string_set(prefix, nfc_device_get_name(instance->nfc_device, NfcDeviceNameTypeFull));
        furi_string_replace(prefix, "Mifare", "MF");
        furi_string_replace(prefix, " Classic", "C"); // MFC
        furi_string_replace(prefix, "Desfire", "Des"); // MF Des
        furi_string_replace(prefix, "Ultralight", "UL"); // MF UL
        furi_string_replace(prefix, " Plus", "P"); // MFP, NTAG I2CP
        furi_string_replace(prefix, " (Unknown)", "");
        furi_string_replace_all(prefix, " ", "_");
        furi_string_replace_all(prefix, "/", "_");
        name_generator_make_auto(
            instance->text_store, NFC_TEXT_STORE_SIZE, furi_string_get_cstr(prefix));
        furi_string_free(prefix);
        furi_string_set(folder_path, NFC_APP_FOLDER);
    } else {
        nfc_text_store_set(instance, "%s", furi_string_get_cstr(instance->file_name));
        path_extract_dirname(furi_string_get_cstr(instance->file_path), folder_path);
    }

    text_input_set_header_text(text_input, "Name the card");
    text_input_set_result_callback(
        text_input,
        nfc_protocol_support_common_text_input_done_callback,
        instance,
        instance->text_store,
        NFC_NAME_SIZE,
        name_is_empty);

    ValidatorIsFile* validator_is_file = validator_is_file_alloc_init(
        furi_string_get_cstr(folder_path),
        NFC_APP_EXTENSION,
        furi_string_get_cstr(instance->file_name));
    text_input_set_validator(text_input, validator_is_file_callback, validator_is_file);

    furi_string_free(folder_path);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewTextInput);
}

static bool
    nfc_protocol_support_scene_save_name_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventTextInputDone) {
            // Write the replacement before dropping what it replaces: deleting first cost the user
            // both copies whenever the save then failed. Normalise a .shd path (Update from Initial
            // Card leaves one here) so the rename check below cannot read it as a different file
            // and delete what was just written.
            FuriString* replaced_path = furi_string_alloc_set(instance->file_path);
            FuriString* replaced_name = furi_string_alloc_set(instance->file_name);
            if(furi_string_end_with_str(replaced_path, NFC_APP_SHADOW_EXTENSION)) {
                furi_string_replace_at(
                    replaced_path, furi_string_size(replaced_path) - 4, 4, NFC_APP_EXTENSION);
            }
            const bool had_file = !furi_string_empty(instance->file_name);

            furi_string_set(instance->file_name, instance->text_store);

            const bool saved = nfc_save(instance);
            if(saved) {
                // Any shadow beside the new file is stale now, and nfc_load_file() prefers a
                // shadow over the card, so leaving one would silently serve the old data back.
                if(!nfc_delete_shadow_file(instance)) {
                    FURI_LOG_E(TAG, "Failed to remove stale shadow file");
                }
                // Compare the way the filesystem does -- /ext is case-insensitive, so a Card ->
                // card rename lands on the same file and must not be treated as a rename.
                if(had_file && !storage_common_equivalent_path(
                                   instance->storage,
                                   furi_string_get_cstr(replaced_path),
                                   furi_string_get_cstr(instance->file_path))) {
                    if(!nfc_delete_file(instance, replaced_path)) {
                        FURI_LOG_E(TAG, "Failed to remove replaced file");
                    }
                }
            } else {
                // nfc_save() rewrote both on its way to failing; put them back, or the app points
                // at a file that was never written while the original is still on disk.
                furi_string_set(instance->file_path, replaced_path);
                furi_string_set(instance->file_name, replaced_name);
            }
            furi_string_free(replaced_name);
            furi_string_free(replaced_path);

            if(saved) {
                scene_manager_next_scene(instance->scene_manager, NfcSceneSaveSuccess);
                dolphin_deed(
                    scene_manager_has_previous_scene(instance->scene_manager, NfcSceneSetType) ?
                        DolphinDeedNfcAddSave :
                        DolphinDeedNfcSave);

                const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
                consumed = nfc_protocol_support_get(protocol, instance)
                               ->scene_save_name.on_event(instance, event);
            } else {
                // nfc_save() left the loading view on, and that one ignores Back
                view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewTextInput);
                consumed = true;
            }
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_save_name_on_exit(NfcApp* instance) {
    void* validator_context = text_input_get_validator_callback_context(instance->text_input);
    text_input_set_validator(instance->text_input, NULL, NULL);
    validator_is_file_free(validator_context);

    text_input_reset(instance->text_input);
}

// Must run before the listener starts: the trace callback is set on an idle Nfc
static void nfc_protocol_support_trace_start(NfcApp* instance) {
    furi_check(!instance->trace);
    // Paused while the system Debug flag is off, which also hides the menu that switches it
    if(instance->trace_mode == NfcTraceModeOff || !furi_hal_rtc_is_flag_set(FuriHalRtcFlagDebug)) {
        return;
    }

    instance->trace = nfc_trace_start(
        instance->nfc, instance->nfc_device, instance->trace_mode == NfcTraceModeOnReaderParity);
}

// Must run after the listener stopped
static uint32_t nfc_protocol_support_trace_stop(NfcApp* instance) {
    if(!instance->trace) return 0;
    const uint32_t lost = nfc_trace_stop(instance->trace);
    instance->trace = NULL;
    return lost;
}

// SceneEmulate
/**
 * @brief Current view displayed on the emulation scene.
 *
 * The emulation scehe has two states: the default one showing information about
 * the card being emulated, and the logs which show the raw data received from the reader.
 *
 * The user has the ability to switch betweeen these two scenes, however the prompt to switch is
 * only shown after some information had appered in the log view.
 */
enum {
    NfcSceneEmulateStateWidget, /**< Widget view is displayed. */
    NfcSceneEmulateStateWidgetLog, /**< Widget view with Log button is displayed */
    NfcSceneEmulateStateTextBox, /**< TextBox view is displayed. */
    NfcSceneEmulateStateTraceLost, /**< Widget view tells that the trace lost frames. */
};

static void nfc_protocol_support_scene_emulate_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        base->scene_emulate.on_enter(instance);
        return;
    }

    Widget* widget = instance->widget;
    TextBox* text_box = instance->text_box;
    FuriString* temp_str = furi_string_alloc();

    widget_add_icon_element(widget, 0, 0, &I_NFC_dolphin_emulation_51x64);

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateUid)) {
        widget_add_string_element(
            widget, 90, 26, AlignCenter, AlignCenter, FontPrimary, "Emulating UID");

        size_t uid_len;
        const uint8_t* uid = nfc_device_get_uid(instance->nfc_device, &uid_len);

        for(size_t i = 0; i < uid_len; ++i) {
            furi_string_cat_printf(temp_str, "%02X ", uid[i]);
        }

        furi_string_trim(temp_str);

    } else {
        widget_add_string_element(
            widget, 90, 26, AlignCenter, AlignCenter, FontPrimary, "Emulating");
        if(!furi_string_empty(instance->file_name)) {
            furi_string_printf(
                temp_str,
                "%s\n%s",
                nfc_device_get_name(instance->nfc_device, NfcDeviceNameTypeFull),
                furi_string_get_cstr(instance->file_name));
        } else {
            furi_string_printf(
                temp_str,
                "Unsaved\n%s",
                nfc_device_get_name(instance->nfc_device, NfcDeviceNameTypeFull));
            furi_string_replace_str(temp_str, "Mifare", "MIFARE");
        }
    }

    widget_add_text_box_element(
        widget, 50, 33, 78, 31, AlignCenter, AlignTop, furi_string_get_cstr(temp_str), false);

    furi_string_free(temp_str);

    text_box_set_font(text_box, TextBoxFontHex);
    text_box_set_focus(text_box, TextBoxFocusEnd);
    furi_string_reset(instance->text_box_store);

    nfc_protocol_support_trace_start(instance);
    // instance->listener is allocated in the respective on_enter() handler
    base->scene_emulate.on_enter(instance);

    scene_manager_set_scene_state(
        instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateWidget);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
    nfc_blink_emulate_start(instance);
}

// Long enough for Back presses from the loading view, which come through only now
#define NFC_TRACE_LOST_MIN_MS (500U)

static uint32_t nfc_protocol_support_scene_emulate_stop_listener(NfcApp* instance);

static void nfc_protocol_support_show_trace_lost(NfcApp* instance, uint32_t lost) {
    widget_reset(instance->widget);
    widget_add_icon_element(instance->widget, 83, 22, &I_WarningDolphinFlip_45x42);
    widget_add_string_element(
        instance->widget, 3, 4, AlignLeft, AlignTop, FontPrimary, "Trace Is Incomplete");
    nfc_text_store_set(
        instance, "Frames lost: %lu\nSD card too slow\nor full, or frames\ntoo long", lost);
    widget_add_string_multiline_element(
        instance->widget, 4, 17, AlignLeft, AlignTop, FontSecondary, instance->text_store);

    scene_manager_set_scene_state(
        instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateTraceLost);
    instance->trace_lost_tick = furi_get_tick();
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool
    nfc_protocol_support_scene_emulate_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    const uint32_t state = scene_manager_get_scene_state(instance->scene_manager, NfcSceneEmulate);

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventListenerUpdate) {
            // Add data button to widget if data is received for the first time. An update can
            // still be queued when Back has stopped the listener
            if(instance->listener && furi_string_size(instance->text_box_store)) {
                widget_add_button_element(
                    instance->widget,
                    GuiButtonTypeCenter,
                    "Log",
                    nfc_protocol_support_common_widget_callback,
                    instance);
                scene_manager_set_scene_state(
                    instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateWidgetLog);
            }
            // Update TextBox data
            text_box_set_text(instance->text_box, furi_string_get_cstr(instance->text_box_store));
            consumed = true;
        } else if(event.event == GuiButtonTypeCenter) {
            if(state == NfcSceneEmulateStateWidgetLog) {
                view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewTextBox);
                scene_manager_set_scene_state(
                    instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateTextBox);
                consumed = true;
            }
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        if(state == NfcSceneEmulateStateTextBox) {
            view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
            scene_manager_set_scene_state(
                instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateWidgetLog);
            consumed = true;
        } else if(instance->trace) {
            // Not in on_exit: `loader close` ends there too, with nobody to read the screen
            nfc_show_loading_popup(instance, true);
            const uint32_t lost = nfc_protocol_support_scene_emulate_stop_listener(instance);
            nfc_show_loading_popup(instance, false);
            if(lost) {
                nfc_blink_stop(instance);
                nfc_protocol_support_show_trace_lost(instance, lost);
                consumed = true;
            }
        } else if(state == NfcSceneEmulateStateTraceLost) {
            consumed = furi_get_tick() - instance->trace_lost_tick <
                       furi_ms_to_ticks(NFC_TRACE_LOST_MIN_MS);
        }
    }

    return consumed;
}

static uint32_t nfc_protocol_support_scene_emulate_stop_listener(NfcApp* instance) {
    // on_enter returns at the failure gate without allocating one, and nfc_listener_stop()
    // furi_checks its argument.
    if(!instance->listener) {
        return nfc_protocol_support_trace_stop(instance);
    }

    nfc_listener_stop(instance->listener);
    const uint32_t trace_lost = nfc_protocol_support_trace_stop(instance);

    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(base->scene_emulate.on_exit) base->scene_emulate.on_exit(instance);

    if(protocol == nfc_listener_get_protocol(instance->listener)) {
        const NfcDeviceData* data = nfc_listener_get_data(instance->listener, protocol);

        if(!nfc_device_is_equal_data(instance->nfc_device, protocol, data)) {
            nfc_device_set_data(instance->nfc_device, protocol, data);
            nfc_save_shadow_file(instance);
        }
    }

    nfc_listener_free(instance->listener);
    instance->listener = NULL;
    return trace_lost;
}

static void nfc_protocol_support_scene_emulate_on_exit(NfcApp* instance) {
    nfc_protocol_support_scene_emulate_stop_listener(instance);

    // Clear view
    widget_reset(instance->widget);
    text_box_reset(instance->text_box);
    furi_string_reset(instance->text_box_store);

    nfc_blink_stop(instance);
}

// SceneWrite
/**
 * @brief Current view displayed on the write scene.
 *
 * The emulation scene has five states, some protocols may not use all states.
 * Protocol handles poller events, when scene state needs to change it should
 * fill text_box_store with a short caption (when applicable) before sending
 * the relevant view dispatcher event.
 */
enum {
    NfcSceneWriteStateSearching, /**< Ask user to touch the card. Event: on_enter, CardLost. Needs caption. */
    NfcSceneWriteStateWriting, /**< Ask not to move while writing. Event: CardDetected. No caption. */
    NfcSceneWriteStateSuccess, /**< Card written successfully. Event: PollerSuccess. No caption. */
    NfcSceneWriteStateFailure, /**< An error is displayed. Event: PollerFailure. Needs caption. */
    NfcSceneWriteStateWrongCard, /**< Wrong card was presented. Event: WrongCard. Needs caption. */
};

static void nfc_protocol_support_scene_write_popup_callback(void* context) {
    NfcApp* instance = context;
    view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventViewExit);
}

void nfc_protocol_support_scene_write_widget_callback(
    GuiButtonType result,
    InputType type,
    void* context) {
    NfcApp* instance = context;
    if(type == InputTypeShort && result == GuiButtonTypeLeft) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventRetry);
    }
}

static void nfc_protocol_support_scene_write_setup_view(NfcApp* instance) {
    Popup* popup = instance->popup;
    Widget* widget = instance->widget;
    popup_reset(popup);
    widget_reset(widget);
    uint32_t state = scene_manager_get_scene_state(instance->scene_manager, NfcSceneWrite);
    NfcView view = NfcViewPopup;

    if(state == NfcSceneWriteStateSearching) {
        popup_set_header(popup, "Writing", 95, 20, AlignCenter, AlignCenter);
        popup_set_text(
            popup,
            furi_string_get_cstr(instance->text_box_store),
            95,
            38,
            AlignCenter,
            AlignCenter);
        popup_set_icon(popup, 0, 8, &I_NFC_manual_60x50);
    } else if(state == NfcSceneWriteStateWriting) {
        popup_set_header(popup, "Writing\nDon't move...", 52, 32, AlignLeft, AlignCenter);
        popup_set_icon(popup, 12, 23, &A_Loading_24);
    } else if(state == NfcSceneWriteStateSuccess) {
        popup_set_header(popup, "Successfully\nwritten!", 126, 2, AlignRight, AlignTop);
        popup_set_icon(popup, 0, 9, &I_DolphinSuccess_91x55);
        popup_set_timeout(popup, 1500);
        popup_set_context(popup, instance);
        popup_set_callback(popup, nfc_protocol_support_scene_write_popup_callback);
        popup_enable_timeout(popup);
    } else if(state == NfcSceneWriteStateFailure) {
        view = NfcViewWidget;
        widget_add_string_element(
            widget, 7, 4, AlignLeft, AlignTop, FontPrimary, "Writing gone wrong!");
        widget_add_string_multiline_element(
            widget,
            7,
            17,
            AlignLeft,
            AlignTop,
            FontSecondary,
            furi_string_get_cstr(instance->text_box_store));
        widget_add_icon_element(widget, 83, 22, &I_WarningDolphinFlip_45x42);
        widget_add_button_element(
            widget,
            GuiButtonTypeLeft,
            "Retry",
            nfc_protocol_support_scene_write_widget_callback,
            instance);
    } else if(state == NfcSceneWriteStateWrongCard) {
        view = NfcViewWidget;
        widget_add_string_element(widget, 3, 4, AlignLeft, AlignTop, FontPrimary, "Wrong card!");
        widget_add_string_multiline_element(
            widget,
            4,
            17,
            AlignLeft,
            AlignTop,
            FontSecondary,
            furi_string_get_cstr(instance->text_box_store));
        widget_add_icon_element(widget, 83, 22, &I_WarningDolphinFlip_45x42);
        widget_add_button_element(
            widget,
            GuiButtonTypeLeft,
            "Retry",
            nfc_protocol_support_scene_write_widget_callback,
            instance);
    }

    view_dispatcher_switch_to_view(instance->view_dispatcher, view);
}

static void nfc_protocol_support_scene_write_on_enter(NfcApp* instance) {
    scene_manager_set_scene_state(
        instance->scene_manager, NfcSceneWrite, NfcSceneWriteStateSearching);
    furi_string_reset(instance->text_box_store);

    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        // Stop at the explanation screen - setup_view() would reset the widget it draws into
        // and start the emulation LED for a write that cannot happen.
        instance->poller = NULL;
        base->scene_write.on_enter(instance);
        return;
    }

    // instance->poller is allocated in the respective on_enter() handler
    base->scene_write.on_enter(instance);

    nfc_protocol_support_scene_write_setup_view(instance);
    nfc_blink_emulate_start(instance);
}

static bool nfc_protocol_support_scene_write_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        uint32_t new_state = -1;
        bool stop_poller = false;

        if(event.event == NfcCustomEventCardDetected) {
            new_state = NfcSceneWriteStateWriting;
            consumed = true;
        } else if(event.event == NfcCustomEventCardLost) {
            new_state = NfcSceneWriteStateSearching;
            consumed = true;
        } else if(event.event == NfcCustomEventPollerSuccess) {
            dolphin_deed(DolphinDeedNfcSave);
            notification_message(instance->notifications, &sequence_success);
            new_state = NfcSceneWriteStateSuccess;
            stop_poller = true;
            consumed = true;
        } else if(event.event == NfcCustomEventPollerFailure) {
            notification_message(instance->notifications, &sequence_error);
            new_state = NfcSceneWriteStateFailure;
            stop_poller = true;
            consumed = true;
        } else if(event.event == NfcCustomEventWrongCard) {
            notification_message(instance->notifications, &sequence_error);
            new_state = NfcSceneWriteStateWrongCard;
            stop_poller = true;
            consumed = true;
        } else if(event.event == NfcCustomEventViewExit) {
            scene_manager_previous_scene(instance->scene_manager);
            consumed = true;
        } else if(event.event == NfcCustomEventRetry) {
            nfc_protocol_support_scenes[NfcProtocolSupportSceneWrite].on_exit(instance);
            nfc_protocol_support_scenes[NfcProtocolSupportSceneWrite].on_enter(instance);
            consumed = true;
        }

        if(stop_poller) {
            if(instance->poller) {
                nfc_poller_stop(instance->poller);
                nfc_poller_free(instance->poller);
                instance->poller = NULL;
            }
            nfc_blink_stop(instance);
        }
        if(new_state != (uint32_t)-1) {
            scene_manager_set_scene_state(instance->scene_manager, NfcSceneWrite, new_state);
            nfc_protocol_support_scene_write_setup_view(instance);
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_write_on_exit(NfcApp* instance) {
    if(instance->poller) {
        nfc_poller_stop(instance->poller);
        nfc_poller_free(instance->poller);
        instance->poller = NULL;
    }

    // Clear view
    popup_reset(instance->popup);
    widget_reset(instance->widget);
    furi_string_reset(instance->text_box_store);

    nfc_blink_stop(instance);
}

static void nfc_protocol_support_scene_rpc_on_enter(NfcApp* instance) {
    UNUSED(instance);
}

static bool nfc_protocol_support_scene_rpc_setup_ui_and_emulate(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);

    if(nfc_protocol_support_failed(base)) {
        // No listener gets allocated, so reporting success would leave the caller believing the
        // card is emulating, and nfc_listener_stop() would take a NULL on session close.
        base->scene_emulate.on_enter(instance);
        return false;
    }

    // Before on_enter, which may replace it (MFC: a non-default PRNG on the first line). The popup
    // after: it keeps the pointer, and an in-place rewrite would not redraw
    nfc_text_store_set(instance, "emulating\n%s", furi_string_get_cstr(instance->file_name));

    nfc_protocol_support_trace_start(instance);
    base->scene_emulate.on_enter(instance);

    popup_set_header(instance->popup, "NFC", 89, 42, AlignCenter, AlignBottom);
    popup_set_text(instance->popup, instance->text_store, 89, 44, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 0, 12, &I_RFIDDolphinSend_97x61);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);

    notification_message(instance->notifications, &sequence_display_backlight_on);
    nfc_blink_emulate_start(instance);

    instance->rpc_state = NfcRpcStateEmulating;
    return true;
}

static NfcCommand
    nfc_protocol_support_scene_rpc_read_callback(NfcGenericEvent event, void* context) {
    NfcApp* instance = context;
    const Iso14443_3aPollerEvent* iso14443_3a_event = event.event_data;

    if(iso14443_3a_event->type != Iso14443_3aPollerEventTypeReady) return NfcCommandContinue;

    // The card stays in the poller's data until read_done frees it
    view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventPollerSuccess);
    return NfcCommandStop;
}

static void nfc_protocol_support_scene_rpc_read_stop(NfcApp* instance) {
    nfc_poller_stop(instance->poller);
    nfc_poller_free(instance->poller);
    instance->poller = NULL;
    nfc_blink_stop(instance);
    instance->rpc_state = NfcRpcStateIdle;
}

static void nfc_protocol_support_scene_rpc_read_start(NfcApp* instance) {
    nfc_show_hold_card_popup(instance, "Reading");
    notification_message(instance->notifications, &sequence_display_backlight_on);
    nfc_blink_read_start(instance);

    instance->poller = nfc_poller_alloc(instance->nfc, NfcProtocolIso14443_3a);
    nfc_poller_start(instance->poller, nfc_protocol_support_scene_rpc_read_callback, instance);
    instance->rpc_state = NfcRpcStateReading;
}

static void nfc_protocol_support_scene_rpc_read_done(NfcApp* instance) {
    // The RPC scene's spare string: on_exit resets it
    FuriString* reply = instance->text_box_store;
    const Iso14443_3aData* data = nfc_poller_get_data(instance->poller);
    furi_string_set_str(reply, "Card uid ");
    for(size_t i = 0; i < data->uid_len; i++) {
        furi_string_cat_printf(reply, "%02X", data->uid[i]);
    }
    // MSB first, as iso14443_3a_save() writes it
    furi_string_cat_printf(
        reply, " atqa %02X%02X sak %02X", data->atqa[1], data->atqa[0], data->sak);
    nfc_protocol_support_scene_rpc_read_stop(instance);

    // Session close clears it from the RPC thread
    RpcAppSystem* rpc_ctx = instance->rpc_ctx;
    if(rpc_ctx) {
        rpc_system_app_exchange_data(
            rpc_ctx, (const uint8_t*)furi_string_get_cstr(reply), furi_string_size(reply));
    }

    popup_set_header(instance->popup, "Read", 97, 15, AlignCenter, AlignTop);
    popup_set_text(instance->popup, NULL, 0, 0, AlignCenter, AlignTop);
    notification_message(instance->notifications, &sequence_success);
}

static bool nfc_protocol_support_scene_rpc_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventRpcReadUid) {
            // nfc_app.c confirmed it; a second ask while reading is the same read
            if(instance->rpc_state == NfcRpcStateIdle) {
                nfc_protocol_support_scene_rpc_read_start(instance);
            }
        } else if(event.event == NfcCustomEventPollerSuccess) {
            // Not after LoadFile cancelled the read: the poller is gone
            if(instance->rpc_state == NfcRpcStateReading) {
                nfc_protocol_support_scene_rpc_read_done(instance);
            }
        } else if(event.event == NfcCustomEventRpcLoadFile) {
            // A host that sends a file has given up on the card
            if(instance->rpc_state == NfcRpcStateReading) {
                nfc_protocol_support_scene_rpc_read_stop(instance);
            }
            bool success = false;
            if(instance->rpc_state == NfcRpcStateIdle) {
                if(nfc_load_file(instance, instance->file_path, false)) {
                    success = nfc_protocol_support_scene_rpc_setup_ui_and_emulate(instance);
                    if(!success) {
                        rpc_system_app_set_error_code(
                            instance->rpc_ctx, RpcAppSystemErrorCodeInternalParse);
                        rpc_system_app_set_error_text(
                            instance->rpc_ctx, "Cannot load protocol plugin");
                    }
                } else {
                    rpc_system_app_set_error_code(
                        instance->rpc_ctx, RpcAppSystemErrorCodeParseFile);
                    rpc_system_app_set_error_text(instance->rpc_ctx, "Cannot load key file");
                }
            }
            rpc_system_app_confirm(instance->rpc_ctx, success);
        } else if(event.event == NfcCustomEventRpcExit) {
            // on_exit stops and saves: a host may read what emulation saved once it has the OK
            scene_manager_stop(instance->scene_manager);
            view_dispatcher_stop(instance->view_dispatcher);
            // The session can close while on_exit saves, and its callback clears rpc_ctx
            if(instance->rpc_ctx) rpc_system_app_confirm(instance->rpc_ctx, true);
        } else if(event.event == NfcCustomEventRpcSessionClose) {
            scene_manager_stop(instance->scene_manager);
            view_dispatcher_stop(instance->view_dispatcher);
        } else if(instance->rpc_state == NfcRpcStateEmulating) {
            // The rest come from the listener
            const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
            nfc_protocol_support_get(protocol, instance)->scene_emulate.on_event(instance, event);
        }
        consumed = true;
    }

    return consumed;
}

static void nfc_protocol_support_scene_rpc_on_exit(NfcApp* instance) {
    if(instance->rpc_state == NfcRpcStateEmulating) {
        nfc_protocol_support_scene_emulate_stop_listener(instance);
    } else if(instance->rpc_state == NfcRpcStateReading) {
        nfc_protocol_support_scene_rpc_read_stop(instance);
    }

    popup_reset(instance->popup);
    text_box_reset(instance->text_box);
    furi_string_reset(instance->text_box_store);

    nfc_blink_stop(instance);
}

static const NfcProtocolSupportCommonSceneBase
    nfc_protocol_support_scenes[NfcProtocolSupportSceneCount] = {
        [NfcProtocolSupportSceneInfo] =
            {
                .on_enter = nfc_protocol_support_scene_info_on_enter,
                .on_event = nfc_protocol_support_scene_info_on_event,
                .on_exit = nfc_protocol_support_scene_info_on_exit,
            },
        [NfcProtocolSupportSceneMoreInfo] =
            {
                .on_enter = nfc_protocol_support_scene_more_info_on_enter,
                .on_event = nfc_protocol_support_scene_more_info_on_event,
                .on_exit = nfc_protocol_support_scene_more_info_on_exit,
            },
        [NfcProtocolSupportSceneRead] =
            {
                .on_enter = nfc_protocol_support_scene_read_on_enter,
                .on_event = nfc_protocol_support_scene_read_on_event,
                .on_exit = nfc_protocol_support_scene_read_on_exit,
            },
        [NfcProtocolSupportSceneReadMenu] =
            {
                .on_enter = nfc_protocol_support_scene_read_menu_on_enter,
                .on_event = nfc_protocol_support_scene_read_menu_on_event,
                .on_exit = nfc_protocol_support_scene_read_saved_menu_on_exit,
            },
        [NfcProtocolSupportSceneReadSuccess] =
            {
                .on_enter = nfc_protocol_support_scene_read_success_on_enter,
                .on_event = nfc_protocol_support_scene_read_success_on_event,
                .on_exit = nfc_protocol_support_scene_read_success_on_exit,
            },
        [NfcProtocolSupportSceneSavedMenu] =
            {
                .on_enter = nfc_protocol_support_scene_saved_menu_on_enter,
                .on_event = nfc_protocol_support_scene_saved_menu_on_event,
                .on_exit = nfc_protocol_support_scene_read_saved_menu_on_exit,
            },
        [NfcProtocolSupportSceneSaveName] =
            {
                .on_enter = nfc_protocol_support_scene_save_name_on_enter,
                .on_event = nfc_protocol_support_scene_save_name_on_event,
                .on_exit = nfc_protocol_support_scene_save_name_on_exit,
            },
        [NfcProtocolSupportSceneEmulate] =
            {
                .on_enter = nfc_protocol_support_scene_emulate_on_enter,
                .on_event = nfc_protocol_support_scene_emulate_on_event,
                .on_exit = nfc_protocol_support_scene_emulate_on_exit,
            },
        [NfcProtocolSupportSceneWrite] =
            {
                .on_enter = nfc_protocol_support_scene_write_on_enter,
                .on_event = nfc_protocol_support_scene_write_on_event,
                .on_exit = nfc_protocol_support_scene_write_on_exit,
            },
        [NfcProtocolSupportSceneRpc] =
            {
                .on_enter = nfc_protocol_support_scene_rpc_on_enter,
                .on_event = nfc_protocol_support_scene_rpc_on_event,
                .on_exit = nfc_protocol_support_scene_rpc_on_exit,
            },
};
