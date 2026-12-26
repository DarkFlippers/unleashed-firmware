#include <subghz/subghz_i.h>
#include "subghz_add_manually_i.h"

void subghz_scene_set_serial_on_enter(void* context) {
    SubGhz* subghz = context;

    subghz_gen_field_enter(subghz, SubGhzGenFieldSerial);
}

bool subghz_scene_set_serial_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubGhzCustomEventByteInputDone) {
            if(!subghz_gen_field_save(subghz, SubGhzGenFieldSerial)) return true;

            // These two have no button to choose
            const bool no_button = subghz->gen_info->type == GenCameAtomo ||
                                   subghz->gen_info->type == GenPhoenixV2;
            scene_manager_next_scene(
                subghz->scene_manager, no_button ? SubGhzSceneSetCounter : SubGhzSceneSetButton);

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
