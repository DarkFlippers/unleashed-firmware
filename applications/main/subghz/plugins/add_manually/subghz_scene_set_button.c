#include <subghz/subghz_i.h>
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

    subghz_gen_field_enter(subghz, SubGhzGenFieldButton);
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
            if(!subghz_gen_field_save(subghz, SubGhzGenFieldButton)) return true;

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
