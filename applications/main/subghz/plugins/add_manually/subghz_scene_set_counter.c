#include <subghz/subghz_i.h>
#include "subghz_add_manually_i.h"

void subghz_scene_set_counter_on_enter(void* context) {
    SubGhz* subghz = context;

    subghz_gen_field_enter(subghz, SubGhzGenFieldCounter);
}

bool subghz_scene_set_counter_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeBack) {
        subghz_gen_field_swap(subghz, SubGhzGenFieldCounter);
    } else if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubGhzCustomEventByteInputDone) {
            if(!subghz_gen_field_save(subghz, SubGhzGenFieldCounter)) return true;

            // The seed scene also asks for the IC of O-Code and the ID byte of AERF
            const GenInfo* info = subghz->gen_info;
            if(info->type == GenFaacSLH || info->type == GenKeeloqSeed ||
               (info->type == GenNiceFlorS && info->nice_flor_s.o_code) ||
               (info->type == GenAERF && info->aerf.custom_byte)) {
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSetSeed);
            } else {
                subghz_scene_set_type_generate_protocol_from_infos(subghz);
            }

            consumed = true;
        }
    }
    return consumed;
}

void subghz_scene_set_counter_on_exit(void* context) {
    SubGhz* subghz = context;

    // Clear view
    byte_input_set_result_callback(subghz->byte_input, NULL, NULL, NULL, NULL, 0);
    byte_input_set_header_text(subghz->byte_input, "");
}
