/**
 * @file subghz_add_manually_i.h
 * @brief Shared between the plugin's own scenes: the type menu's labels, and the steps that turn a
 *        chosen type and band into a generated protocol.
 */
#pragma once

#include <subghz/subghz_i.h>

/** The type's row in the menu, or NULL for a variant that has no row of its own. */
const char* subghz_set_type_name(SetType type);

/** Send the index of the chosen row as a custom event. */
void subghz_scene_set_type_submenu_callback(void* context, uint32_t index);

/** Reset gen_info and fill it with freshly generated data for @p type. */
void subghz_scene_set_type_fill(SubGhz* subghz, SetType type);

/** Generate the protocol from gen_info, or open the scene of the first field it needs.
 *  Returns whether the event was consumed; a failed generation puts up its own error screen. */
bool subghz_scene_set_type_proceed(SubGhz* subghz);

/** Generate the protocol from gen_info and advance to save or error. */
bool subghz_scene_set_type_generate_protocol_from_infos(SubGhz* subghz);
