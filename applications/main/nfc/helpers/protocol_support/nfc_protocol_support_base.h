/**
 * @file nfc_protocol_support_base.h
 * @brief Abstract interface for application-level protocol support.
 */
#pragma once

#include <core/string.h>

#include "../../nfc_app.h"
#include "../../nfc_app_i.h"

#include <lib/flipper_application/flipper_application.h>

/**
 * @brief Scene entry handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportOnEnter)(NfcApp* instance);

/**
 * @brief Scene event handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 * @param[in] event scene manager event that has occurred.
 * @returns true if the event was handled, false otherwise.
 */
typedef bool (*NfcProtocolSupportOnEvent)(NfcApp* instance, SceneManagerEvent event);

/**
 * @brief Abstract scene interface.
 *
 * on_exit() handler is not implemented due to being redundant.
 */
typedef struct {
    NfcProtocolSupportOnEnter on_enter; /**< Pointer to the on_enter() function. */
    NfcProtocolSupportOnEvent on_event; /**< Pointer to the on_event() function. */
} NfcProtocolSupportSceneBase;

/**
 * @brief Scene exit handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportOnExit)(NfcApp* instance);

/**
 * @brief Protocol-specific scene interface.
 *
 * Needs on_exit as well as on_enter/on_event. The common scenes get their teardown from the app's
 * own wrapper around each one; an extra scene has no such wrapper, so whatever it started - a
 * poller, a dictionary handle, the LED - it has to stop itself. Any handler may be NULL.
 */
typedef struct {
    NfcProtocolSupportOnEnter on_enter; /**< Pointer to the on_enter() function, or NULL. */
    NfcProtocolSupportOnEvent on_event; /**< Pointer to the on_event() function, or NULL. */
    NfcProtocolSupportOnExit on_exit; /**< Pointer to the on_exit() function, or NULL. */
} NfcProtocolSupportExtraScene;

/**
 * @brief Abstract protocol support interface.
 */
typedef struct {
    const uint32_t features; /**< Feature bitmask supported by the protocol. */

    /**
     * @brief Optional per-card feature bitmask.
     *
     * When non-NULL, this overrides @c features and is evaluated against the currently loaded card,
     * letting a protocol vary its feature set by card type (e.g. an identity-only variant that
     * emulates UID only and has no memory dump). Receives the app instance for card-data access.
     */
    uint32_t (*get_features)(NfcApp* instance);

    /**
     * @brief Handlers for protocol-specific info scene.
     *
     * This scene displays general information about a saved or recently read card.
     * It may include a button that will lead to more information being shown.
     */
    NfcProtocolSupportSceneBase scene_info;

    /**
     * @brief Handlers for protocol-specific extended info scene.
     *
     * This scene shows more information about a saved or
     * recently read card, such as memory dumps.
     *
     * It may include (a) button(s) and/or menu(s) that will lead to
     * protocol-specific scenes not covered in this helper.
     */
    NfcProtocolSupportSceneBase scene_more_info;

    /**
     * @brief Handlers for protocol-specific read scene.
     *
     * This scene is activated when a read operation is in progress.
     * It is responsible for creating a poller and for handling its events.
     */
    NfcProtocolSupportSceneBase scene_read;

    /**
     * @brief Handlers for protocol-specific read menu scene.
     *
     * This scene presents the user with options available for the
     * recenly read card. Such options may include:
     * * Saving
     * * Getting information
     * * Emulating etc.
     */
    NfcProtocolSupportSceneBase scene_read_menu;

    /**
     * @brief Handlers for protocol-specific read success scene.
     *
     * This scene is activated after a successful read operation.
     * It is responsible for displaying a very short summary about
     * the card that was just read.
     */
    NfcProtocolSupportSceneBase scene_read_success;

    /**
     * @brief Handlers for protocol-specific saved file menu scene.
     *
     * This scene presents the user with options available for a
     * card loaded from file. Such options may include:
     * * Renaming
     * * Deleting
     * * Getting information
     * * Emulating etc.
     */
    NfcProtocolSupportSceneBase scene_saved_menu;

    /**
     * @brief Handlers for protocol-specific name entry scene.
     *
     * This scene is used to enter a file name when saving or renaming a file.
     */
    NfcProtocolSupportSceneBase scene_save_name;

    /**
     * @brief Handlers for protocol-specific emulate scene.
     *
     * This scene is activated when an emulation operation is in progress.
     * It is responsible for creating a listener and for handling its events.
     * on_exit, or NULL, runs once the listener has stopped, before it is freed. on_event gets
     * the custom events the listener sends only while a companion app emulates over RPC.
     */
    NfcProtocolSupportExtraScene scene_emulate;

    /**
     * @brief Handlers for protocol-specific write scene.
     *
     * This scene is activated when a write operation is in progress.
     * It is responsible for creating a poller, handling its events and
     * displaying short captions for what is happening.
     */
    NfcProtocolSupportSceneBase scene_write;

    /**
     * @brief Protocol-specific scenes that have no common equivalent.
     *
     * The scenes above exist for every protocol, so the app can name them. Everything else -
     * dictionary attacks, unlock flows, key listings, extended info screens - exists for one
     * protocol only, and used to live in the app image where it stayed resident even when that
     * protocol was nowhere near the reader.
     *
     * A protocol lists those scenes here instead, indexed by its own enumeration, and ships a
     * thunk in the app for each one that names the protocol and the index - see
     * scenes/nfc_scene_mf_classic_dict_attack.c. This array supplies the handler.
     *
     * Leave both fields zeroed if the protocol has no extra scenes.
     */
    const NfcProtocolSupportExtraScene* extra_scenes;
    size_t extra_scenes_count;
} NfcProtocolSupportBase;

/**
 * @brief Unique string identifier for protocol support plugins.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN_APP_ID "NfcProtocolSupportPlugin"

/**
 * @brief Currently supported plugin API version.
 *
 * Bumped to 2 when NfcProtocolSupportBase gained extra_scenes, to 3 when MfUltralightAuth
 * gained its outcome field, and to 4 when scene_emulate gained on_exit: the struct layout changed, so a plugin built against the older
 * layout must be refused rather than read or write past its own end.
 *
 * This constant guards the whole app-plugin ABI, not just this struct: plugins also dereference
 * NfcApp, and address extra scenes by index. Reordering either - or changing NfcApp's layout -
 * needs a bump too, since a stale .fal would otherwise dispatch the wrong scene silently.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN_API_VERSION 4

/**
 * @brief Protocol support plugin interface.
 */
typedef struct {
    NfcProtocol protocol; /**< Identifier of the protocol this plugin implements. */
    const NfcProtocolSupportBase* base; /**< Pointer to the protocol support interface. */
} NfcProtocolSupportPlugin;

#define NFC_PROTOCOL_SUPPORT_PLUGIN(name, protocol)                              \
    static const NfcProtocolSupportPlugin nfc_protocol_support_##name##_desc = { \
        protocol,                                                                \
        &nfc_protocol_support_##name,                                            \
    };                                                                           \
                                                                                 \
    static const FlipperAppPluginDescriptor plugin_descriptor_##name = {         \
        .appid = NFC_PROTOCOL_SUPPORT_PLUGIN_APP_ID,                             \
        .ep_api_version = NFC_PROTOCOL_SUPPORT_PLUGIN_API_VERSION,               \
        .entry_point = &nfc_protocol_support_##name##_desc,                      \
    };                                                                           \
                                                                                 \
    const FlipperAppPluginDescriptor* nfc_##name##_ep(void) {                    \
        return &plugin_descriptor_##name;                                        \
    }
