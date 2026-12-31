#include <subghz/subghz_i.h>
#include "subghz_txrx_create_protocol_key.h"

#include <machine/endian.h>
#include <lib/subghz/blocks/custom_btn.h>

#define TAG "SubGhzSetSeed"

void subghz_scene_set_seed_byte_input_callback(void* context) {
    SubGhz* subghz = context;

    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventByteInputDone);
}

/* The scene state is which of a type's values is being asked for; only O-Code with
 * a certificate has a second one. */
static bool subghz_scene_set_seed_is_second(SubGhz* subghz) {
    return scene_manager_get_scene_state(subghz->scene_manager, SubGhzSceneSetSeed);
}

// Byte input edits the value in place, big endian. Call on enter, and again on Save and on Back
static uint8_t* subghz_scene_set_seed_swap(SubGhz* subghz, uint8_t* size) {
    uint8_t* byte_ptr = NULL;
    uint8_t byte_count = 0;
    bool swap = true;

    switch(subghz->gen_info->type) {
    case GenFaacSLH:
        byte_ptr = (uint8_t*)&subghz->gen_info->faac_slh.seed;
        byte_count = sizeof(subghz->gen_info->faac_slh.seed);
        break;
    case GenKeeloqSeed:
        byte_ptr = (uint8_t*)&subghz->gen_info->keeloq_seed.seed;
        byte_count = sizeof(subghz->gen_info->keeloq_seed.seed);
        break;
    case GenNiceFlorS:
        // Nice O-Code only - plain Flor-S and Nice One never reach this scene
        if(subghz_scene_set_seed_is_second(subghz)) {
            // already a byte array, so it needs no reordering either way
            byte_ptr = subghz->gen_info->nice_flor_s.cert;
            byte_count = sizeof(subghz->gen_info->nice_flor_s.cert);
            swap = false;
        } else {
            byte_ptr = (uint8_t*)&subghz->gen_info->nice_flor_s.ic;
            byte_count = sizeof(subghz->gen_info->nice_flor_s.ic);
        }
        break;
    case GenAERF:
        byte_ptr = &subghz->gen_info->aerf.installer_byte;
        byte_count = sizeof(subghz->gen_info->aerf.installer_byte);
        swap = false;
        break;
    // Not needed for these types
    case GenKeeloq:
    case GenAlutechAt4n:
    case GenSomfyTelis:
    case GenSomfyKeytis:
    case GenKingGatesStylo4k:
    case GenBenincaARC:
    case GenJarolift:
    case GenDitecGOL4:
    case GenSecPlus2:
    case GenPhoenixV2:
    case GenPrastel:
    case GenBelKorn:
    case GenPPA:
    case GenData:
    case GenSecPlus1:
    case GenCameAtomo:
    default:
        furi_crash("Not implemented");
        break;
    }

    furi_assert(byte_ptr);
    furi_assert(byte_count > 0);

    if(swap) {
        if(byte_count == 2) {
            *((uint16_t*)byte_ptr) = __bswap16(*((uint16_t*)byte_ptr)); // Convert
        } else {
            *((uint32_t*)byte_ptr) = __bswap32(*((uint32_t*)byte_ptr)); // Convert
        }
    }

    if(size) *size = byte_count;
    return byte_ptr;
}

void subghz_scene_set_seed_on_enter(void* context) {
    SubGhz* subghz = context;

    uint8_t byte_count = 0;
    uint8_t* byte_ptr = subghz_scene_set_seed_swap(subghz, &byte_count);

    // Setup view
    ByteInput* byte_input = subghz->byte_input;
    // Monarch, Phantom/Hiland, FAAC_FIX, Dea_Mio and Stilmatic reuse seed for their hop
    // discriminator and O-Code asks for its installer code here, so ask for each by the right name
    const char* header = "Enter SEED in hex";
    if(subghz->gen_info->type == GenAERF) {
        header = "Enter ID byte in hex";
    } else if(subghz->gen_info->type == GenNiceFlorS) {
        header = subghz_scene_set_seed_is_second(subghz) ? "Enter CERT in hex" : "Enter IC in hex";
    } else if(
        (subghz->gen_info->type == GenKeeloqSeed) &&
        ((strcmp(subghz->gen_info->keeloq_seed.manuf, "Monarch") == 0) ||
         (strcmp(subghz->gen_info->keeloq_seed.manuf, "Phantom_Hiland") == 0) ||
         (strcmp(subghz->gen_info->keeloq_seed.manuf, "FAAC_FIX") == 0) ||
         (strcmp(subghz->gen_info->keeloq_seed.manuf, "Dea_Mio") == 0) ||
         (strcmp(subghz->gen_info->keeloq_seed.manuf, "Stilmatic") == 0))) {
        header = "Enter DISC. in hex";
    }
    byte_input_set_header_text(byte_input, header);
    byte_input_set_result_callback(
        byte_input, subghz_scene_set_seed_byte_input_callback, NULL, subghz, byte_ptr, byte_count);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdByteInput);
}

bool subghz_scene_set_seed_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;
    bool generated_protocol = false;
    if(event.type == SceneManagerEventTypeBack) {
        subghz_scene_set_seed_swap(subghz, NULL);
    } else if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubGhzCustomEventByteInputDone) {
            subghz_scene_set_seed_swap(subghz, NULL);

            subghz_custom_btns_reset();
            switch(subghz->gen_info->type) {
            case GenFaacSLH:
                generated_protocol = subghz_txrx_gen_faac_slh_protocol(
                    subghz->txrx,
                    subghz->gen_info->mod,
                    subghz->gen_info->freq,
                    subghz->gen_info->faac_slh.serial,
                    subghz->gen_info->faac_slh.btn,
                    subghz->gen_info->faac_slh.cnt,
                    subghz->gen_info->faac_slh.seed,
                    subghz->gen_info->faac_slh.manuf);
                break;
            case GenKeeloqSeed:
                generated_protocol = subghz_txrx_gen_keeloq_seed_protocol(
                    subghz->txrx,
                    subghz->gen_info->mod,
                    subghz->gen_info->freq,
                    subghz->gen_info->keeloq_seed.serial,
                    subghz->gen_info->keeloq_seed.btn,
                    subghz->gen_info->keeloq_seed.cnt,
                    subghz->gen_info->keeloq_seed.seed,
                    subghz->gen_info->keeloq_seed.manuf);
                break;
            case GenNiceFlorS:
                if(!subghz_scene_set_seed_is_second(subghz) &&
                   subghz->gen_info->nice_flor_s.cert_wanted) {
                    /* Ask for the certificate on the same view rather than pushing
                     * the scene again, so Back still leaves in one step. */
                    scene_manager_set_scene_state(subghz->scene_manager, SubGhzSceneSetSeed, 1);
                    subghz_scene_set_seed_on_enter(subghz);
                    return true;
                }
                generated_protocol = subghz_txrx_gen_nice_flor_s_protocol(
                    subghz->txrx,
                    subghz->gen_info->mod,
                    subghz->gen_info->freq,
                    subghz->gen_info->nice_flor_s.serial,
                    subghz->gen_info->nice_flor_s.btn,
                    subghz->gen_info->nice_flor_s.cnt,
                    subghz->gen_info->nice_flor_s.nice_one,
                    subghz->gen_info->nice_flor_s.o_code,
                    subghz->gen_info->nice_flor_s.ic,
                    (uint32_t)subghz->gen_info->nice_flor_s.cert[0] << 16 |
                        (uint32_t)subghz->gen_info->nice_flor_s.cert[1] << 8 |
                        subghz->gen_info->nice_flor_s.cert[2]);
                break;
            case GenAERF:
                generated_protocol = subghz_txrx_gen_aerf_protocol(
                    subghz->txrx,
                    subghz->gen_info->mod,
                    subghz->gen_info->freq,
                    subghz->gen_info->aerf.serial,
                    subghz->gen_info->aerf.btn,
                    subghz->gen_info->aerf.cnt,
                    subghz->gen_info->aerf.installer_byte);
                break;
            // Not needed for these types
            case GenKeeloq:
            case GenAlutechAt4n:
            case GenSomfyTelis:
            case GenSomfyKeytis:
            case GenKingGatesStylo4k:
            case GenBenincaARC:
            case GenJarolift:
            case GenDitecGOL4:
            case GenSecPlus2:
            case GenPhoenixV2:
            case GenPrastel:
            case GenBelKorn:
            case GenPPA:
            case GenData:
            case GenSecPlus1:
            case GenCameAtomo:
            default:
                furi_crash("Not implemented");
                break;
            }

            consumed = true;

            if(!generated_protocol) {
                furi_string_set(
                    subghz->error_str, "Function requires\nan SD card with\nfresh databases.");
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneShowError);
            } else {
                subghz_file_name_clear(subghz);
                scene_manager_set_scene_state(
                    subghz->scene_manager, SubGhzSceneSaveName, SubGhzCustomEventManagerSet);

                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSaveName);
            }
        }
    }
    return consumed;
}

void subghz_scene_set_seed_on_exit(void* context) {
    SubGhz* subghz = context;

    scene_manager_set_scene_state(subghz->scene_manager, SubGhzSceneSetSeed, 0);
    // Clear view
    byte_input_set_result_callback(subghz->byte_input, NULL, NULL, NULL, NULL, 0);
    byte_input_set_header_text(subghz->byte_input, "");
}
