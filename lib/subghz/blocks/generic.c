#include "generic_i.h"
#include "custom_btn_i.h"
#include <lib/toolbox/stream/stream.h>
#include <lib/flipper_format/flipper_format_i.h>

#define TAG "SubGhzBlockGeneric"

// Main things: subghz protocols working (serialize, deserialize, decode and encode)
// with flipper_format data isolated from upper level subghz functions and structures.
// So if we need change something inside of protocol data - we need use this API from protocols to get and set data

SubGhzBlockGenericGlobal subghz_block_generic_global; //global structure for subghz

// On this little-endian CPU, bswap64 leaves the value's bytes in .sub (big-endian) order
bool subghz_block_generic_write_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t value) {
    value = __builtin_bswap64(value);
    return flipper_format_write_hex(flipper_format, key, (const uint8_t*)&value, sizeof(value));
}

bool subghz_block_generic_update_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t value) {
    value = __builtin_bswap64(value);
    return flipper_format_update_hex(flipper_format, key, (const uint8_t*)&value, sizeof(value));
}

bool subghz_block_generic_insert_or_update_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t value) {
    value = __builtin_bswap64(value);
    return flipper_format_insert_or_update_hex(
        flipper_format, key, (const uint8_t*)&value, sizeof(value));
}

bool subghz_block_generic_read_hex_u64(
    FlipperFormat* flipper_format,
    const char* key,
    uint64_t* value) {
    uint64_t big_endian;
    if(!flipper_format_read_hex(flipper_format, key, (uint8_t*)&big_endian, sizeof(big_endian))) {
        return false;
    }
    *value = __builtin_bswap64(big_endian);
    return true;
}

void subghz_block_generic_global_counter_override_set(uint32_t counter) {
    subghz_block_generic_global.new_cnt = counter; // set global variable
    subghz_block_generic_global.cnt_need_override = true; // set flag for protocols
}

bool subghz_block_generic_global_counter_override_get(uint32_t* counter) {
    // if override flag was enabled then return succes TRUE and return overrided counter, else return success = FALSE
    // we cut counter bits length to available protocol bits length by the logical AND function
    if(subghz_block_generic_global.cnt_need_override) {
        *counter = subghz_block_generic_global.new_cnt &
                   ((0xFFFFFFFF >> (32 - subghz_block_generic_global.cnt_length_bit)));
        subghz_block_generic_global.cnt_need_override = false;
        return true;
    } else {
        return false;
    }
}

void subghz_block_generic_step_counter(uint32_t* cnt, uint32_t max) {
    if(subghz_block_generic_global_counter_override_get(cnt)) return;

    const int32_t mult = furi_hal_subghz_get_rolling_counter_mult();
    if(mult == -0x7FFFFFFF) {
        subghz_block_generic_step_counter_ofex(cnt, max);
    } else {
        *cnt += mult;
        if(*cnt > max) *cnt = 0;
    }
}

void subghz_block_generic_step_counter_ofex(uint32_t* cnt, uint32_t max) {
    if(*cnt >= max) {
        *cnt = 0;
    } else if(*cnt == 0 || *cnt == max - 1) {
        (*cnt)++;
    } else {
        *cnt = max - 1;
    }
}

void subghz_block_generic_global_button_override_set(uint8_t button) {
    subghz_block_generic_global.new_btn = button; // set global variable
    subghz_block_generic_global.btn_need_override = true; // set flag for protocols
}

bool subghz_block_generic_global_button_override_get(uint8_t* button) {
    // if override flag was enabled then return succes TRUE and return overrided button, else return success = FALSE
    // we cut button bits length to available protocol bits length by the logical AND function
    if(subghz_block_generic_global.btn_need_override) {
        *button = subghz_block_generic_global.new_btn &
                  ((0xFF >> (8 - subghz_block_generic_global.btn_length_bit)));
        subghz_block_generic_global.btn_need_override = false;
        // Forget the original button, or the next edit brings it back. Programming mode has to stay
        subghz_custom_btn_set_original(0);
        return true;
    } else {
        return false;
    }
}

void subghz_block_generic_global_reset(void* p) {
    UNUSED(p);
    // dont reset endless_tx, its used in protocols yield function to undless TX
    bool tmp = subghz_block_generic_global.endless_tx;
    memset(&subghz_block_generic_global, 0, sizeof(subghz_block_generic_global));
    subghz_block_generic_global.endless_tx = tmp;
}

void subghz_block_generic_get_preset_name(const char* preset_name, FuriString* preset_str) {
    const char* preset_name_temp;
    if(!strcmp(preset_name, "AM270")) {
        preset_name_temp = "FuriHalSubGhzPresetOok270Async";
    } else if(!strcmp(preset_name, "AM650")) {
        preset_name_temp = "FuriHalSubGhzPresetOok650Async";
    } else if(!strcmp(preset_name, "FM238")) {
        preset_name_temp = "FuriHalSubGhzPreset2FSKDev238Async";
    } else if(!strcmp(preset_name, "FM12K")) {
        preset_name_temp = "FuriHalSubGhzPreset2FSKDev12KAsync";
    } else if(!strcmp(preset_name, "FM476")) {
        preset_name_temp = "FuriHalSubGhzPreset2FSKDev476Async";
    } else {
        preset_name_temp = "FuriHalSubGhzPresetCustom";
    }
    furi_string_set(preset_str, preset_name_temp);
}

SubGhzProtocolStatus subghz_block_generic_serialize(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_check(instance);
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    FuriString* temp_str;
    temp_str = furi_string_alloc();
    do {
        stream_clean(flipper_format_get_raw_stream(flipper_format));
        if(!flipper_format_write_header_cstr(
               flipper_format, SUBGHZ_KEY_FILE_TYPE, SUBGHZ_KEY_FILE_VERSION)) {
            FURI_LOG_E(TAG, "Unable to add header");
            res = SubGhzProtocolStatusErrorParserHeader;
            break;
        }

        if(!flipper_format_write_uint32(flipper_format, "Frequency", &preset->frequency, 1)) {
            FURI_LOG_E(TAG, "Unable to add Frequency");
            res = SubGhzProtocolStatusErrorParserFrequency;
            break;
        }

        subghz_block_generic_get_preset_name(furi_string_get_cstr(preset->name), temp_str);
        if(!flipper_format_write_string_cstr(
               flipper_format, "Preset", furi_string_get_cstr(temp_str))) {
            FURI_LOG_E(TAG, "Unable to add Preset");
            res = SubGhzProtocolStatusErrorParserPreset;
            break;
        }
        if(!strcmp(furi_string_get_cstr(temp_str), "FuriHalSubGhzPresetCustom")) {
            if(!flipper_format_write_string_cstr(
                   flipper_format, "Custom_preset_module", "CC1101")) {
                FURI_LOG_E(TAG, "Unable to add Custom_preset_module");
                res = SubGhzProtocolStatusErrorParserCustomPreset;
                break;
            }
            if(!flipper_format_write_hex(
                   flipper_format, "Custom_preset_data", preset->data, preset->data_size)) {
                FURI_LOG_E(TAG, "Unable to add Custom_preset_data");
                res = SubGhzProtocolStatusErrorParserCustomPreset;
                break;
            }
        }
        if(!flipper_format_write_string_cstr(flipper_format, "Protocol", instance->protocol_name)) {
            FURI_LOG_E(TAG, "Unable to add Protocol");
            res = SubGhzProtocolStatusErrorParserProtocolName;
            break;
        }
        uint32_t temp = instance->data_count_bit;
        if(!flipper_format_write_uint32(flipper_format, "Bit", &temp, 1)) {
            FURI_LOG_E(TAG, "Unable to add Bit");
            res = SubGhzProtocolStatusErrorParserBitCount;
            break;
        }

        if(!subghz_block_generic_write_hex_u64(flipper_format, "Key", instance->data)) {
            FURI_LOG_E(TAG, "Unable to add Key");
            res = SubGhzProtocolStatusErrorParserKey;
            break;
        }

        // Nice One - Manual adding support
        if(instance->data_count_bit == 72 &&
           (strcmp(instance->protocol_name, "Nice FloR-S") == 0)) {
            uint32_t temp = (instance->data_2 >> 4) & 0xFFFFF;
            if(!flipper_format_write_uint32(flipper_format, "Data", &temp, 1)) {
                FURI_LOG_E(TAG, "Unable to add Data");
                break;
            }
        }
        res = SubGhzProtocolStatusOk;
    } while(false);
    furi_string_free(temp_str);
    return res;
}

SubGhzProtocolStatus
    subghz_block_generic_deserialize(SubGhzBlockGeneric* instance, FlipperFormat* flipper_format) {
    furi_check(instance);

    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    FuriString* temp_str;
    temp_str = furi_string_alloc();
    uint32_t temp_data = 0;

    do {
        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            res = SubGhzProtocolStatusErrorParserOthers;
            break;
        }
        if(!flipper_format_read_uint32(flipper_format, "Bit", (uint32_t*)&temp_data, 1)) {
            FURI_LOG_E(TAG, "Missing Bit");
            res = SubGhzProtocolStatusErrorParserBitCount;
            break;
        }
        instance->data_count_bit = (uint16_t)temp_data;

        if(!subghz_block_generic_read_hex_u64(flipper_format, "Key", &instance->data)) {
            FURI_LOG_E(TAG, "Missing Key");
            res = SubGhzProtocolStatusErrorParserKey;
            break;
        }

        res = SubGhzProtocolStatusOk;
    } while(0);

    furi_string_free(temp_str);

    return res;
}

SubGhzProtocolStatus subghz_block_generic_deserialize_check_count_bit(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format,
    uint16_t count_bit) {
    furi_check(instance);
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;
    do {
        ret = subghz_block_generic_deserialize(instance, flipper_format);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }
        if(instance->data_count_bit != count_bit) {
            FURI_LOG_D(TAG, "Wrong number of bits in key");
            ret = SubGhzProtocolStatusErrorValueBitCount;
            break;
        }
    } while(false);
    return ret;
}
