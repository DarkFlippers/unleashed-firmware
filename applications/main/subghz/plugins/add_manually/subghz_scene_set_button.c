#include <subghz/subghz_i.h>
#include "subghz_txrx_create_protocol_key.h"
#include "subghz_add_manually_i.h"

#define TAG "SubGhzSetButton"

// Event bytes a real 5834-4 sends: one loop bit per button, 0x02 is always set
static const struct {
    const char* name;
    uint8_t code;
} honeywell_buttons[] = {
    {"Arm Away", 0x12},
    {"Arm Stay", 0x42},
    {"Disarm", 0x22},
    {"Panic", 0x82},
};

void subghz_scene_set_button_byte_input_callback(void* context) {
    SubGhz* subghz = context;

    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventByteInputDone);
}

void subghz_scene_set_button_on_enter(void* context) {
    SubGhz* subghz = context;

    if(subghz->gen_info->type == GenHoneywell) {
        submenu_set_header(subghz->submenu, subghz_set_type_name(SetTypeHoneywell5834));
        for(size_t i = 0; i < COUNT_OF(honeywell_buttons); i++) {
            submenu_add_item(
                subghz->submenu,
                honeywell_buttons[i].name,
                i,
                subghz_scene_set_type_submenu_callback,
                subghz);
        }
        view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdMenu);
        return;
    }

    uint8_t* byte_ptr = NULL;
    uint8_t byte_count = 0;

    switch(subghz->gen_info->type) {
    case GenFaacSLH:
        byte_ptr = &subghz->gen_info->faac_slh.btn;
        byte_count = sizeof(subghz->gen_info->faac_slh.btn);
        break;
    case GenKeeloq:
        byte_ptr = &subghz->gen_info->keeloq.btn;
        byte_count = sizeof(subghz->gen_info->keeloq.btn);
        break;
    case GenKeeloqSeed:
        byte_ptr = &subghz->gen_info->keeloq_seed.btn;
        byte_count = sizeof(subghz->gen_info->keeloq_seed.btn);
        break;
    case GenAlutechAt4n:
        byte_ptr = &subghz->gen_info->alutech_at_4n.btn;
        byte_count = sizeof(subghz->gen_info->alutech_at_4n.btn);
        break;
    case GenSomfyTelis:
        byte_ptr = &subghz->gen_info->somfy_telis.btn;
        byte_count = sizeof(subghz->gen_info->somfy_telis.btn);
        break;
    case GenSomfyKeytis:
        byte_ptr = &subghz->gen_info->somfy_keytis.btn;
        byte_count = sizeof(subghz->gen_info->somfy_keytis.btn);
        break;
    case GenKingGatesStylo4k:
        byte_ptr = &subghz->gen_info->kinggates_stylo_4k.btn;
        byte_count = sizeof(subghz->gen_info->kinggates_stylo_4k.btn);
        break;
    case GenBenincaARC:
        byte_ptr = &subghz->gen_info->beninca_arc.btn;
        byte_count = sizeof(subghz->gen_info->beninca_arc.btn);
        break;
    case GenJarolift:
        byte_ptr = &subghz->gen_info->jarolift.btn;
        byte_count = sizeof(subghz->gen_info->jarolift.btn);
        break;
    case GenDitecGOL4:
        byte_ptr = &subghz->gen_info->ditec_gol4.btn;
        byte_count = sizeof(subghz->gen_info->ditec_gol4.btn);
        break;
    case GenNiceFlorS:
        byte_ptr = &subghz->gen_info->nice_flor_s.btn;
        byte_count = sizeof(subghz->gen_info->nice_flor_s.btn);
        break;
    case GenSecPlus2:
        byte_ptr = &subghz->gen_info->sec_plus_2.btn;
        byte_count = sizeof(subghz->gen_info->sec_plus_2.btn);
        break;
    case GenPrastel:
        byte_ptr = &subghz->gen_info->prastel.btn;
        byte_count = sizeof(subghz->gen_info->prastel.btn);
        break;
    case GenBelKorn:
        byte_ptr = &subghz->gen_info->belkorn.btn;
        byte_count = sizeof(subghz->gen_info->belkorn.btn);
        break;
    case GenPPA:
        byte_ptr = &subghz->gen_info->ppa.btn;
        byte_count = sizeof(subghz->gen_info->ppa.btn);
        break;
    case GenNeroRadio:
        byte_ptr = &subghz->gen_info->nero_radio.btn;
        byte_count = sizeof(subghz->gen_info->nero_radio.btn);
        break;
    case GenAERF:
        byte_ptr = &subghz->gen_info->aerf.btn;
        byte_count = sizeof(subghz->gen_info->aerf.btn);
        break;
    // Not needed for these types
    case GenPhoenixV2:
    case GenData:
    case GenSecPlus1:
    case GenCameAtomo:
    default:
        furi_crash("Not implemented");
        break;
    }

    furi_assert(byte_ptr);
    furi_assert(byte_count > 0);

    // Setup view
    ByteInput* byte_input = subghz->byte_input;
    byte_input_set_header_text(byte_input, "Enter BUTTON in hex");
    byte_input_set_result_callback(
        byte_input,
        subghz_scene_set_button_byte_input_callback,
        NULL,
        subghz,
        byte_ptr,
        byte_count);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdByteInput);
}

bool subghz_scene_set_button_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(subghz->gen_info->type == GenHoneywell) {
            if(event.event < COUNT_OF(honeywell_buttons)) {
                subghz->gen_info->honeywell.btn = honeywell_buttons[event.event].code;
                subghz_scene_set_type_generate_protocol_from_infos(subghz);
                consumed = true;
            }
        } else if(event.event == SubGhzCustomEventByteInputDone) {
            switch(subghz->gen_info->type) {
            case GenFaacSLH:
            case GenKeeloq:
            case GenKeeloqSeed:
            case GenAlutechAt4n:
            case GenSomfyTelis:
            case GenKingGatesStylo4k:
            case GenBenincaARC:
            case GenJarolift:
            case GenDitecGOL4:
            case GenNiceFlorS:
            case GenSomfyKeytis:
            case GenSecPlus2:
            case GenPrastel:
            case GenBelKorn:
            case GenPPA:
            case GenAERF:
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSetCounter);
                break;
            case GenNeroRadio:
                subghz_scene_set_type_generate_protocol_from_infos(subghz);
                break;
            // Not needed for these types
            case GenCameAtomo:
            case GenPhoenixV2:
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

void subghz_scene_set_button_on_exit(void* context) {
    SubGhz* subghz = context;

    // Clear view
    byte_input_set_result_callback(subghz->byte_input, NULL, NULL, NULL, NULL, 0);
    byte_input_set_header_text(subghz->byte_input, "");
    submenu_reset(subghz->submenu);
}
