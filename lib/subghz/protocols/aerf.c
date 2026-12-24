#include "aerf.h"

#include "public_api.h"
#include "keeloq_common.h"
#include "../subghz_keystore.h"
#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/generic_i.h"
#include "../blocks/math.h"
#include "../blocks/custom_btn_i.h"
#include "common.h"

#define TAG SUBGHZ_PROTOCOL_AERF_NAME

/*
 * AERF rolling-code gate remotes (KeeLoq HCS362 69-bit PWM, 433.92 MHz OOK).
 *
 * Frame on air (Te ~= 280 us):
 *   - preamble : 16 x (Te H, Te L)
 *   - header   : (Te H, 10*Te L)
 *   - data     : 69 PWM cells, bit1 = (Te H, 2Te L), bit0 = (2Te H, Te L)
 *                cells  0..31 = hop (encrypted, LSB first)
 *                cells 32..63 = fix = btn[31:28] | serial[27:0] (LSB first)
 *                cell  64     = VLOW
 *                cells 65..66 = HCS361/362 2-bit CRC over cells 0..64
 *                cells 67..68 = Q0, Q1 (0, 0)
 *   - gap      : ~47*Te before the next frame
 *
 * Manufacturer keys are loaded from SubGhzKeystore entries of type KEELOQ_LEARNING_AERF (14).
 */

#define AERF_KEY_BITS     64u
#define AERF_TRAILER_BITS 5u
#define AERF_FRAME_BITS   (AERF_KEY_BITS + AERF_TRAILER_BITS)
#define AERF_PREAMBLE_LEN 16u
#define AERF_PREAMBLE_MIN 10u
#define AERF_UPLOAD_SIZE  ((AERF_PREAMBLE_LEN * 2u) + 2u + (AERF_FRAME_BITS * 2u))

#define AERF_CELL_MIN    180u
#define AERF_CELL_MAX    420u
#define AERF_HDR_GAP_MIN 2200u
#define AERF_HDR_GAP_MAX 3500u

static const SubGhzBlockConst subghz_protocol_aerf_const = {
    .te_short = 280,
    .te_long = 560,
    .te_delta = 126,
    .min_count_bit_for_found = AERF_KEY_BITS,
};

struct SubGhzProtocolDecoderAERF {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    SubGhzKeystore* keystore;
    uint16_t header_count;
    uint32_t te;
    uint32_t te_delta;
    uint8_t trailer;
};
SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderAERF);

struct SubGhzProtocolEncoderAERF {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    SubGhzKeystore* keystore;
};
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(SubGhzProtocolEncoderAERF);

typedef enum {
    AERFDecoderStepReset = 0,
    AERFDecoderStepCheckPreamble,
    AERFDecoderStepSaveDuration,
    AERFDecoderStepCheckDuration,
} AERFDecoderStep;

typedef struct {
    const char* name;
    uint64_t man;
    uint16_t cnt;
    uint8_t ovr;
    uint8_t key_byte;
    bool valid;
    bool from_sweep;
} AerfRecovered;

static SubGhzProtocolStatus subghz_protocol_decoder_aerf_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);

const SubGhzProtocolDecoder subghz_protocol_aerf_decoder = {
    .alloc = subghz_protocol_decoder_aerf_alloc,
    .free = subghz_protocol_decoder_common_free,

    .feed = subghz_protocol_decoder_aerf_feed,
    .reset = subghz_protocol_decoder_common_reset,

    .get_hash_data = subghz_protocol_decoder_common_get_hash_data,
    .serialize = subghz_protocol_decoder_aerf_serialize,
    .deserialize = subghz_protocol_decoder_aerf_deserialize,
    .get_string = subghz_protocol_decoder_aerf_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_aerf_encoder = {
    .alloc = subghz_protocol_encoder_aerf_alloc,
    .free = subghz_protocol_encoder_common_free,

    .deserialize = subghz_protocol_encoder_aerf_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_aerf = {
    .name = SUBGHZ_PROTOCOL_AERF_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_aerf_decoder,
    .encoder = &subghz_protocol_aerf_encoder,
};

static uint8_t __attribute__((noinline)) subghz_protocol_aerf_crc(uint64_t data, uint8_t vlow) {
    uint8_t crc0 = 0;
    uint8_t crc1 = 0;
    for(uint8_t i = 0; i < 65u; i++) {
        uint8_t din = (i < 64u) ? (uint8_t)((data >> i) & 1u) : (vlow & 1u);
        uint8_t nc1 = crc0 ^ din;
        crc0 = (nc1 ^ crc1) & 1u;
        crc1 = nc1 & 1u;
    }
    return (uint8_t)(crc0 | (crc1 << 1));
}

static uint64_t subghz_protocol_aerf_key_for_byte(uint64_t base_key, uint8_t b) {
    const uint8_t swapped = (uint8_t)((b << 4) | (b >> 4));
    return (base_key & 0x00FFFFFF00FFFFFFULL) | ((uint64_t)b << 56) | ((uint64_t)swapped << 24);
}

static bool subghz_protocol_aerf_try_key(
    uint32_t serial,
    uint8_t btn,
    uint32_t hop,
    uint64_t mf_key,
    AerfRecovered* out) {
    const uint64_t man = subghz_protocol_keeloq_common_learning_aerf(serial, mf_key);
    const uint32_t pt = subghz_protocol_keeloq_common_decrypt(hop, man);
    if(((uint8_t)(pt >> 28) == btn) && (((pt >> 16) & 0x3FFu) == (serial & 0x3FFu))) {
        out->man = man;
        out->cnt = (uint16_t)(pt & 0xFFFFu);
        out->ovr = (uint8_t)((pt >> 26) & 0x3u);
        out->valid = true;
        return true;
    }
    return false;
}

static const SubGhzKey* subghz_protocol_aerf_find_entry(
    SubGhzKeystore* keystore,
    uint8_t target,
    uint64_t* base_key,
    const char** otros_name) {
    const SubGhzKey* match = NULL;
    for
        M_EACH(entry, *subghz_keystore_get_data(keystore), SubGhzKeyArray_t) {
            if(entry->type != KEELOQ_LEARNING_AERF) continue;
            const uint8_t top = (uint8_t)(entry->key >> 56);
            if((*base_key == 0) || (top == 0)) {
                *base_key = entry->key;
                if((top == 0) && otros_name) {
                    *otros_name = furi_string_get_cstr(entry->name);
                }
            }
            if(top == target) {
                match = entry;
            }
        }
    return match;
}

static bool subghz_protocol_aerf_recover(
    uint32_t fix,
    uint32_t hop,
    uint32_t seed,
    SubGhzKeystore* keystore,
    AerfRecovered* out) {
    *out = (AerfRecovered){.name = "Unknown"};
    if(!keystore) return false;

    const uint32_t serial = fix & 0x0FFFFFFFu;
    const uint8_t btn = (uint8_t)(fix >> 28);
    uint64_t base_key = 0;
    const char* otros_name = NULL;

    if(seed != 0) {
        const uint8_t pinned = (uint8_t)(seed - 1u);
        const SubGhzKey* entry =
            subghz_protocol_aerf_find_entry(keystore, pinned, &base_key, &otros_name);
        if(entry && subghz_protocol_aerf_try_key(serial, btn, hop, entry->key, out)) {
            out->name = furi_string_get_cstr(entry->name);
            out->key_byte = pinned;
            return true;
        }
        if(!entry && (base_key != 0) &&
           subghz_protocol_aerf_try_key(
               serial, btn, hop, subghz_protocol_aerf_key_for_byte(base_key, pinned), out)) {
            out->name = otros_name ? otros_name : "AERF_Otros";
            out->key_byte = pinned;
            out->from_sweep = true;
            return true;
        }
    }

    for
        M_EACH(entry, *subghz_keystore_get_data(keystore), SubGhzKeyArray_t) {
            if(entry->type != KEELOQ_LEARNING_AERF) continue;
            const uint8_t top = (uint8_t)(entry->key >> 56);
            if((base_key == 0) || (top == 0)) {
                base_key = entry->key;
                if(top == 0) {
                    otros_name = furi_string_get_cstr(entry->name);
                }
            }
            if(subghz_protocol_aerf_try_key(serial, btn, hop, entry->key, out)) {
                out->name = furi_string_get_cstr(entry->name);
                out->key_byte = top;
                return true;
            }
        }

    if(base_key != 0) {
        const char* fallback_name = otros_name ? otros_name : "AERF_Otros";
        for(uint8_t b = 0; b < 0x10u; b++) {
            if(subghz_protocol_aerf_try_key(
                   serial, btn, hop, subghz_protocol_aerf_key_for_byte(base_key, b), out)) {
                out->name = fallback_name;
                out->key_byte = b;
                out->from_sweep = true;
                return true;
            }
        }
    }

    return false;
}

static void
    subghz_protocol_aerf_read_seed(SubGhzBlockGeneric* generic, FlipperFormat* flipper_format) {
    uint8_t seed = 0;
    generic->seed = 0;
    if(flipper_format_rewind(flipper_format) &&
       flipper_format_read_hex(flipper_format, "Seed", &seed, 1)) {
        generic->seed = (uint32_t)seed + 1u;
    }
}

static uint8_t subghz_protocol_aerf_get_btn_code(void) {
    const uint8_t orig = subghz_custom_btn_get_original();
    const uint8_t custom_btn_id = subghz_custom_btn_get();
    if((custom_btn_id == SUBGHZ_CUSTOM_BTN_OK) || (orig == 0)) {
        return orig;
    }

    static const uint8_t btns[4] = {0x2, 0x4, 0x8, 0xA};
    const uint8_t idx = custom_btn_id - 1u;
    uint8_t k = 0;
    for(uint8_t i = 0; i < 4u; i++) {
        if(btns[i] == orig) continue;
        if(k == idx) return btns[i];
        k++;
    }
    return 0x1;
}

void* subghz_protocol_encoder_aerf_alloc(SubGhzEnvironment* environment) {
    SubGhzProtocolEncoderAERF* instance = subghz_protocol_encoder_common_alloc(
        sizeof(SubGhzProtocolEncoderAERF), &subghz_protocol_aerf, 3, AERF_UPLOAD_SIZE);
    instance->keystore = subghz_environment_get_keystore(environment);
    return instance;
}

bool subghz_protocol_aerf_create_data(
    void* context,
    FlipperFormat* flipper_format,
    uint32_t serial,
    uint8_t btn,
    uint16_t cnt,
    uint8_t installer_byte,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolEncoderAERF* instance = context;
    if(!instance->keystore) return false;

    uint64_t base_key = 0;
    const SubGhzKey* entry =
        subghz_protocol_aerf_find_entry(instance->keystore, installer_byte, &base_key, NULL);
    uint64_t mf_key = 0;
    if(entry) {
        mf_key = entry->key;
    } else {
        if(base_key == 0) return false;
        mf_key = subghz_protocol_aerf_key_for_byte(base_key, installer_byte);
    }

    serial &= 0x0FFFFFFFu;
    btn &= 0xFu;
    const uint64_t man = subghz_protocol_keeloq_common_learning_aerf(serial, mf_key);
    const uint32_t plain = ((uint32_t)btn << 28) | ((serial & 0x3FFu) << 16) | cnt;
    const uint32_t hop = subghz_protocol_keeloq_common_encrypt(plain, man);
    const uint32_t fix = ((uint32_t)btn << 28) | serial;

    instance->generic.data = ((uint64_t)fix << 32) | hop;
    instance->generic.data_count_bit = AERF_KEY_BITS;

    SubGhzProtocolStatus res =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if((res == SubGhzProtocolStatusOk) &&
       !flipper_format_write_hex(flipper_format, "Seed", &installer_byte, 1)) {
        res = SubGhzProtocolStatusError;
    }

    return res == SubGhzProtocolStatusOk;
}

static void subghz_protocol_encoder_aerf_add_bit(
    SubGhzProtocolEncoderAERF* instance,
    size_t* index,
    bool bit,
    uint32_t low_override) {
    const uint32_t te_short = subghz_protocol_aerf_const.te_short;
    const uint32_t te_long = subghz_protocol_aerf_const.te_long;
    instance->encoder.upload[(*index)++] = level_duration_make(true, bit ? te_short : te_long);
    instance->encoder.upload[(*index)++] =
        level_duration_make(false, low_override ? low_override : (bit ? te_long : te_short));
}

static bool subghz_protocol_encoder_aerf_get_upload(SubGhzProtocolEncoderAERF* instance) {
    furi_assert(instance);

    const uint32_t fix = (uint32_t)(instance->generic.data >> 32);
    const uint32_t hop = (uint32_t)(instance->generic.data & 0xFFFFFFFF);
    AerfRecovered rec;
    if(!subghz_protocol_aerf_recover(fix, hop, instance->generic.seed, instance->keystore, &rec)) {
        return false;
    }

    instance->generic.serial = fix & 0x0FFFFFFFu;
    instance->generic.btn = (uint8_t)(fix >> 28);
    instance->generic.cnt = rec.cnt;

    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original(instance->generic.btn);
    }
    uint8_t btn = subghz_protocol_aerf_get_btn_code();
    subghz_block_generic_global_button_override_get(&btn);
    btn &= 0xFu;

    if(!subghz_block_generic_global_counter_override_get(&instance->generic.cnt)) {
        // 0 keeps the counter: the app sends that way to restore the original button
        const int32_t mult = furi_hal_subghz_get_rolling_counter_mult();
        if(mult != -0x7FFFFFFF) {
            instance->generic.cnt += mult;
        } else if((instance->generic.cnt == 0) || (instance->generic.cnt >= 0xFFFEu)) {
            // OFEX (overflow experimental) mode: 0, 1, FFFE, FFFF
            instance->generic.cnt++;
        } else {
            instance->generic.cnt = 0xFFFEu;
        }
        if(instance->generic.cnt > 0xFFFFu) instance->generic.cnt = 0;
    }

    const uint32_t new_fix = ((uint32_t)btn << 28) | instance->generic.serial;
    const uint32_t plain = ((uint32_t)btn << 28) | ((uint32_t)rec.ovr << 26) |
                           ((instance->generic.serial & 0x3FFu) << 16) |
                           (instance->generic.cnt & 0xFFFFu);
    const uint32_t new_hop = subghz_protocol_keeloq_common_encrypt(plain, rec.man);
    instance->generic.data = ((uint64_t)new_fix << 32) | new_hop;
    instance->generic.btn = btn;

    const uint32_t te_short = subghz_protocol_aerf_const.te_short;
    size_t index = 0;

    for(uint8_t i = 0; i < AERF_PREAMBLE_LEN; i++) {
        instance->encoder.upload[index++] = level_duration_make(true, te_short);
        instance->encoder.upload[index++] = level_duration_make(false, te_short);
    }
    instance->encoder.upload[index++] = level_duration_make(true, te_short);
    instance->encoder.upload[index++] = level_duration_make(false, te_short * 10u);

    for(uint8_t i = 0; i < AERF_KEY_BITS; i++) {
        subghz_protocol_encoder_aerf_add_bit(
            instance, &index, bit_read(instance->generic.data, i), 0);
    }

    const uint8_t trailer = (uint8_t)(subghz_protocol_aerf_crc(instance->generic.data, 0) << 1);
    for(uint8_t i = 0; i < AERF_TRAILER_BITS; i++) {
        const uint32_t low = (i == AERF_TRAILER_BITS - 1u) ? (te_short * 47u) : 0;
        subghz_protocol_encoder_aerf_add_bit(instance, &index, (trailer >> i) & 1u, low);
    }

    instance->encoder.size_upload = index;
    return true;
}

SubGhzProtocolStatus
    subghz_protocol_encoder_aerf_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderAERF* instance = context;
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    do {
        res = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic, flipper_format, AERF_KEY_BITS);
        if(res != SubGhzProtocolStatusOk) break;

        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);
        subghz_protocol_aerf_read_seed(&instance->generic, flipper_format);

        if(!subghz_protocol_encoder_aerf_get_upload(instance)) {
            res = SubGhzProtocolStatusErrorEncoderGetUpload;
            break;
        }

        if(!flipper_format_rewind(flipper_format)) {
            res = SubGhzProtocolStatusErrorParserOthers;
            break;
        }
        if(!subghz_block_generic_update_hex_u64(flipper_format, "Key", instance->generic.data)) {
            res = SubGhzProtocolStatusErrorParserKey;
            break;
        }

        instance->encoder.front = 0;
        instance->encoder.is_running = true;
    } while(false);

    return res;
}

void* subghz_protocol_decoder_aerf_alloc(SubGhzEnvironment* environment) {
    SubGhzProtocolDecoderAERF* instance = subghz_protocol_decoder_common_alloc(
        sizeof(SubGhzProtocolDecoderAERF), &subghz_protocol_aerf);
    instance->keystore = subghz_environment_get_keystore(environment);
    return instance;
}

static void
    subghz_protocol_decoder_aerf_add_bit(SubGhzProtocolDecoderAERF* instance, uint8_t bit) {
    if(instance->decoder.decode_count_bit < AERF_KEY_BITS) {
        subghz_protocol_blocks_add_bit(&instance->decoder, bit);
    } else {
        const uint8_t idx = instance->decoder.decode_count_bit - AERF_KEY_BITS;
        if(idx < AERF_TRAILER_BITS) {
            instance->trailer |= (uint8_t)((bit & 1u) << idx);
        }
        instance->decoder.decode_count_bit++;
    }
}

void subghz_protocol_decoder_aerf_feed(void* context, bool level, uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderAERF* instance = context;

    switch(instance->decoder.parser_step) {
    case AERFDecoderStepReset:
        if(level && (duration >= AERF_CELL_MIN) && (duration <= AERF_CELL_MAX)) {
            instance->decoder.parser_step = AERFDecoderStepCheckPreamble;
            instance->header_count++;
        } else {
            instance->header_count = 0;
        }
        return;

    case AERFDecoderStepCheckPreamble:
        if(!level) {
            if((duration >= AERF_CELL_MIN) && (duration <= AERF_CELL_MAX)) {
                instance->decoder.parser_step = AERFDecoderStepReset;
                return;
            }
            if((instance->header_count >= AERF_PREAMBLE_MIN) && (duration >= AERF_HDR_GAP_MIN) &&
               (duration <= AERF_HDR_GAP_MAX)) {
                const uint32_t te = duration / 10u;
                instance->te = te;
                instance->te_delta = (te * 45u) / 100u;
                instance->decoder.decode_data = 0;
                instance->decoder.decode_count_bit = 0;
                instance->trailer = 0;
                instance->decoder.parser_step = AERFDecoderStepSaveDuration;
                return;
            }
        }
        break;

    case AERFDecoderStepSaveDuration:
        if(level) {
            instance->decoder.te_last = duration;
            instance->decoder.parser_step = AERFDecoderStepCheckDuration;
            return;
        }
        break;

    case AERFDecoderStepCheckDuration:
        if(!level) {
            const uint32_t te = instance->te;
            const uint32_t td = instance->te_delta;
            const uint32_t hi = instance->decoder.te_last;
            if(duration >= te * 5u) {
                if(DURATION_DIFF(hi, te) < td) {
                    subghz_protocol_decoder_aerf_add_bit(instance, 1);
                } else if(DURATION_DIFF(hi, te * 2u) < td * 2u) {
                    subghz_protocol_decoder_aerf_add_bit(instance, 0);
                }
                if(instance->decoder.decode_count_bit == AERF_FRAME_BITS) {
                    const uint64_t data = subghz_protocol_blocks_reverse_key(
                        instance->decoder.decode_data, AERF_KEY_BITS);
                    if(((instance->trailer >> 1) & 3u) ==
                       subghz_protocol_aerf_crc(data, instance->trailer & 1u)) {
                        instance->generic.data = data;
                        instance->generic.data_count_bit = AERF_KEY_BITS;
                        instance->generic.seed = 0;
                        if(instance->base.callback) {
                            instance->base.callback(&instance->base, instance->base.context);
                        }
                    }
                }
                break;
            }
            if(DURATION_DIFF(hi + duration, te * 3u) < td * 2u) {
                if((DURATION_DIFF(hi, te) < td) && (DURATION_DIFF(duration, te * 2u) < td * 2u)) {
                    subghz_protocol_decoder_aerf_add_bit(instance, 1);
                    instance->decoder.parser_step = AERFDecoderStepSaveDuration;
                    return;
                }
                if((DURATION_DIFF(hi, te * 2u) < td * 2u) && (DURATION_DIFF(duration, te) < td)) {
                    subghz_protocol_decoder_aerf_add_bit(instance, 0);
                    instance->decoder.parser_step = AERFDecoderStepSaveDuration;
                    return;
                }
            }
        }
        break;
    }

    instance->decoder.parser_step = AERFDecoderStepReset;
    instance->header_count = 0;
    instance->decoder.decode_data = 0;
    instance->decoder.decode_count_bit = 0;
    instance->trailer = 0;
}

static SubGhzProtocolStatus subghz_protocol_decoder_aerf_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolDecoderAERF* instance = context;
    SubGhzProtocolStatus res =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if(res == SubGhzProtocolStatusOk) {
        const uint32_t fix = (uint32_t)(instance->generic.data >> 32);
        const uint32_t hop = (uint32_t)(instance->generic.data & 0xFFFFFFFF);
        AerfRecovered rec;
        if(subghz_protocol_aerf_recover(
               fix, hop, instance->generic.seed, instance->keystore, &rec) &&
           !flipper_format_write_hex(flipper_format, "Seed", &rec.key_byte, 1)) {
            res = SubGhzProtocolStatusError;
        }
    }
    return res;
}

SubGhzProtocolStatus
    subghz_protocol_decoder_aerf_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderAERF* instance = context;
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic, flipper_format, AERF_KEY_BITS);
    if(ret == SubGhzProtocolStatusOk) {
        subghz_protocol_aerf_read_seed(&instance->generic, flipper_format);
    }
    return ret;
}

void subghz_protocol_decoder_aerf_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderAERF* instance = context;

    const uint32_t fix = (uint32_t)(instance->generic.data >> 32);
    const uint32_t hop = (uint32_t)(instance->generic.data & 0xFFFFFFFF);
    instance->generic.serial = fix & 0x0FFFFFFFu;
    instance->generic.btn = (uint8_t)(fix >> 28);

    AerfRecovered rec;
    subghz_protocol_aerf_recover(fix, hop, instance->generic.seed, instance->keystore, &rec);
    instance->generic.cnt = rec.cnt;

    if(subghz_custom_btn_get_original() == 0) {
        subghz_custom_btn_set_original(instance->generic.btn);
    }
    subghz_custom_btn_set_max(4);

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.btn_length_bit = 4;

    if(rec.valid) {
        subghz_block_generic_global.cnt_is_available = true;
        subghz_block_generic_global.current_cnt = instance->generic.cnt;
        subghz_block_generic_global.cnt_length_bit = 16;

        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX    Cnt:%04lX\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            "bit",
            fix,
            hop,
            fix,
            instance->generic.cnt,
            hop,
            instance->generic.btn,
            rec.name);
        if(rec.from_sweep) {
            furi_string_cat_printf(output, " [%02X]", rec.key_byte);
        }
    } else {
        subghz_block_generic_global.cnt_is_available = false;

        furi_string_cat_printf(
            output,
            "%s %d%s\r\n"
            "Key:%08lX%08lX\r\n"
            "Fix:0x%08lX    Cnt:????\r\n"
            "Hop:0x%08lX    Btn:%01X\r\n"
            "MF:%s",
            instance->generic.protocol_name,
            instance->generic.data_count_bit,
            "bit",
            fix,
            hop,
            fix,
            hop,
            instance->generic.btn,
            rec.name);
    }
}
