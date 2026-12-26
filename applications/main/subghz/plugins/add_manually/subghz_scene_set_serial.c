#include <subghz/subghz_i.h>
#include "subghz_txrx_create_protocol_key.h"

#include <machine/endian.h>

#define TAG "SubGhzSetSerial"

void subghz_scene_set_serial_byte_input_callback(void* context) {
    SubGhz* subghz = context;

    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventByteInputDone);
}

void subghz_scene_set_serial_on_enter(void* context) {
    SubGhz* subghz = context;

    uint8_t* byte_ptr = NULL;
    uint8_t byte_count = 0;

    switch(subghz->gen_info->type) {
    case GenFaacSLH:
        byte_ptr = (uint8_t*)&subghz->gen_info->faac_slh.serial;
        byte_count = sizeof(subghz->gen_info->faac_slh.serial);
        break;
    case GenKeeloq:
        byte_ptr = (uint8_t*)&subghz->gen_info->keeloq.serial;
        byte_count = sizeof(subghz->gen_info->keeloq.serial);
        break;
    case GenCameAtomo:
        byte_ptr = (uint8_t*)&subghz->gen_info->came_atomo.serial;
        byte_count = sizeof(subghz->gen_info->came_atomo.serial);
        break;
    case GenKeeloqSeed:
        byte_ptr = (uint8_t*)&subghz->gen_info->keeloq_seed.serial;
        byte_count = sizeof(subghz->gen_info->keeloq_seed.serial);
        break;
    case GenAlutechAt4n:
        byte_ptr = (uint8_t*)&subghz->gen_info->alutech_at_4n.serial;
        byte_count = sizeof(subghz->gen_info->alutech_at_4n.serial);
        break;
    case GenSomfyTelis:
        byte_ptr = (uint8_t*)&subghz->gen_info->somfy_telis.serial;
        byte_count = sizeof(subghz->gen_info->somfy_telis.serial);
        break;
    case GenSomfyKeytis:
        byte_ptr = (uint8_t*)&subghz->gen_info->somfy_keytis.serial;
        byte_count = sizeof(subghz->gen_info->somfy_keytis.serial);
        break;
    case GenKingGatesStylo4k:
        byte_ptr = (uint8_t*)&subghz->gen_info->kinggates_stylo_4k.serial;
        byte_count = sizeof(subghz->gen_info->kinggates_stylo_4k.serial);
        break;
    case GenBenincaARC:
        byte_ptr = (uint8_t*)&subghz->gen_info->beninca_arc.serial;
        byte_count = sizeof(subghz->gen_info->beninca_arc.serial);
        break;
    case GenJarolift:
        byte_ptr = (uint8_t*)&subghz->gen_info->jarolift.serial;
        byte_count = sizeof(subghz->gen_info->jarolift.serial);
        break;
    case GenDitecGOL4:
        byte_ptr = (uint8_t*)&subghz->gen_info->ditec_gol4.serial;
        byte_count = sizeof(subghz->gen_info->ditec_gol4.serial);
        break;
    case GenNiceFlorS:
        byte_ptr = (uint8_t*)&subghz->gen_info->nice_flor_s.serial;
        byte_count = sizeof(subghz->gen_info->nice_flor_s.serial);
        break;
    case GenSecPlus2:
        byte_ptr = (uint8_t*)&subghz->gen_info->sec_plus_2.serial;
        byte_count = sizeof(subghz->gen_info->sec_plus_2.serial);
        break;
    case GenPhoenixV2:
        byte_ptr = (uint8_t*)&subghz->gen_info->phoenix_v2.serial;
        byte_count = sizeof(subghz->gen_info->phoenix_v2.serial);
        break;
    case GenPrastel:
        byte_ptr = (uint8_t*)&subghz->gen_info->prastel.serial;
        byte_count = sizeof(subghz->gen_info->prastel.serial);
        break;
    case GenBelKorn:
        byte_ptr = subghz->gen_info->belkorn.serial;
        byte_count = sizeof(subghz->gen_info->belkorn.serial);
        break;
    case GenPPA:
        byte_ptr = (uint8_t*)&subghz->gen_info->ppa.serial;
        byte_count = sizeof(subghz->gen_info->ppa.serial);
        break;
    case GenNeroRadio:
        byte_ptr = (uint8_t*)&subghz->gen_info->nero_radio.serial;
        byte_count = sizeof(subghz->gen_info->nero_radio.serial);
        break;
    case GenAERF:
        byte_ptr = (uint8_t*)&subghz->gen_info->aerf.serial;
        byte_count = sizeof(subghz->gen_info->aerf.serial);
        break;
    case GenHoneywell:
        byte_ptr = (uint8_t*)&subghz->gen_info->honeywell.serial;
        byte_count = sizeof(subghz->gen_info->honeywell.serial);
        break;
    // Not needed for these types
    case GenData:
    case GenSecPlus1:
    default:
        furi_crash("Not implemented");
        break;
    }

    furi_assert(byte_ptr);
    furi_assert(byte_count > 0);

    // The 5 bytes of BelKorn are big endian already
    if(byte_count == sizeof(uint32_t)) {
        *((uint32_t*)byte_ptr) = __bswap32(*((uint32_t*)byte_ptr)); // Convert
    }

    // Setup view
    ByteInput* byte_input = subghz->byte_input;
    byte_input_set_header_text(byte_input, "Enter SERIAL in hex");
    byte_input_set_result_callback(
        byte_input,
        subghz_scene_set_serial_byte_input_callback,
        NULL,
        subghz,
        byte_ptr,
        byte_count);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdByteInput);
}

bool subghz_scene_set_serial_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubGhzCustomEventByteInputDone) {
            // Swap bytes
            switch(subghz->gen_info->type) {
            case GenFaacSLH:
                subghz->gen_info->faac_slh.serial = __bswap32(subghz->gen_info->faac_slh.serial);
                break;
            case GenKeeloq:
                subghz->gen_info->keeloq.serial = __bswap32(subghz->gen_info->keeloq.serial);
                break;
            case GenCameAtomo:
                subghz->gen_info->came_atomo.serial =
                    __bswap32(subghz->gen_info->came_atomo.serial);
                break;
            case GenKeeloqSeed:
                subghz->gen_info->keeloq_seed.serial =
                    __bswap32(subghz->gen_info->keeloq_seed.serial);
                break;
            case GenAlutechAt4n:
                subghz->gen_info->alutech_at_4n.serial =
                    __bswap32(subghz->gen_info->alutech_at_4n.serial);
                break;
            case GenSomfyTelis:
                subghz->gen_info->somfy_telis.serial =
                    __bswap32(subghz->gen_info->somfy_telis.serial);
                break;
            case GenSomfyKeytis:
                subghz->gen_info->somfy_keytis.serial =
                    __bswap32(subghz->gen_info->somfy_keytis.serial);
                break;
            case GenKingGatesStylo4k:
                subghz->gen_info->kinggates_stylo_4k.serial =
                    __bswap32(subghz->gen_info->kinggates_stylo_4k.serial);
                break;
            case GenJarolift:
                subghz->gen_info->jarolift.serial = __bswap32(subghz->gen_info->jarolift.serial);
                break;
            case GenDitecGOL4:
                subghz->gen_info->ditec_gol4.serial =
                    __bswap32(subghz->gen_info->ditec_gol4.serial);
                break;
            case GenBenincaARC:
                subghz->gen_info->beninca_arc.serial =
                    __bswap32(subghz->gen_info->beninca_arc.serial);
                break;
            case GenNiceFlorS:
                subghz->gen_info->nice_flor_s.serial =
                    __bswap32(subghz->gen_info->nice_flor_s.serial);
                break;
            case GenSecPlus2:
                subghz->gen_info->sec_plus_2.serial =
                    __bswap32(subghz->gen_info->sec_plus_2.serial);
                break;
            case GenPhoenixV2:
                subghz->gen_info->phoenix_v2.serial =
                    __bswap32(subghz->gen_info->phoenix_v2.serial);
                break;
            case GenPrastel:
                subghz->gen_info->prastel.serial = __bswap32(subghz->gen_info->prastel.serial);
                break;
            case GenPPA:
                subghz->gen_info->ppa.serial = __bswap32(subghz->gen_info->ppa.serial);
                break;
            case GenNeroRadio:
                subghz->gen_info->nero_radio.serial =
                    __bswap32(subghz->gen_info->nero_radio.serial);
                break;
            case GenAERF:
                subghz->gen_info->aerf.serial = __bswap32(subghz->gen_info->aerf.serial);
                break;
            case GenHoneywell: {
                const uint32_t serial = __bswap32(subghz->gen_info->honeywell.serial);
                if(serial > 0xFFFFF) {
                    notification_message(subghz->notifications, &sequence_error);
                    byte_input_set_header_text(subghz->byte_input, "Serial must be <= 0xFFFFF");
                    // Re-binding resets ByteInput to the keyboard view (alternate input
                    // hides the header) and moves the cursor to byte 0 to clear high bits.
                    byte_input_set_result_callback(
                        subghz->byte_input,
                        subghz_scene_set_serial_byte_input_callback,
                        NULL,
                        subghz,
                        (uint8_t*)&subghz->gen_info->honeywell.serial,
                        sizeof(subghz->gen_info->honeywell.serial));
                    return true;
                }
                subghz->gen_info->honeywell.serial = serial;
                break;
            }
            case GenBelKorn: // Big endian already
                break;
            // Not needed for these types
            case GenData:
            case GenSecPlus1:
            default:
                furi_crash("Not implemented");
                break;
            }

            switch(subghz->gen_info->type) {
            case GenFaacSLH:
            case GenKeeloq:
            case GenKeeloqSeed:
            case GenAlutechAt4n:
            case GenSomfyTelis:
            case GenSomfyKeytis:
            case GenKingGatesStylo4k:
            case GenBenincaARC:
            case GenJarolift:
            case GenDitecGOL4:
            case GenNiceFlorS:
            case GenSecPlus2:
            case GenPrastel:
            case GenBelKorn:
            case GenPPA:
            case GenNeroRadio:
            case GenAERF:
            case GenHoneywell:
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSetButton);
                break;
            case GenCameAtomo:
            case GenPhoenixV2:
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSetCounter);
                break;
            // Not needed for these types
            case GenData:
            case GenSecPlus1:
            default:
                furi_crash("Not implemented");
                break;
            }

            consumed = true;
        }
    }
    return consumed;
}

void subghz_scene_set_serial_on_exit(void* context) {
    SubGhz* subghz = context;

    // Clear view
    byte_input_set_result_callback(subghz->byte_input, NULL, NULL, NULL, NULL, 0);
    byte_input_set_header_text(subghz->byte_input, "");
}
