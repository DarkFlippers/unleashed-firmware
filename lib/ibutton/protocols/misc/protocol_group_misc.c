#include "protocol_group_misc.h"

#include <furi_hal_rfid.h>
#include <furi_hal_ibutton.h>
#include <furi_hal_resources.h>

#include <toolbox/protocols/protocol_dict.h>

#include "protocol_group_misc_defs.h"

#include "../../ibutton_write_targets_i.h"

#define TAG "iButtonMisc"

#define IBUTTON_MISC_READ_TIMEOUT 100

// Listening starts at the RW057CM's power-up: it starts its code within ~90 ms, and a frame lasts
// a few ms
#define IBUTTON_MISC_HEAR_TIMEOUT 500

#define IBUTTON_MISC_DATA_KEY_KEY_COMMON "Data"

typedef struct {
    ProtocolDict* dict;
    ProtocolId emulate_id;
    OneWireHost* host;
    // The last code a listen heard: the decoders go on, so their own copy does not last
    iButtonProtocolData* heard;
} iButtonProtocolGroupMisc;

static iButtonProtocolGroupMisc* ibutton_protocol_group_misc_alloc(void) {
    iButtonProtocolGroupMisc* group = malloc(sizeof(iButtonProtocolGroupMisc));

    group->dict = protocol_dict_alloc(ibutton_protocols_misc_dict, iButtonProtocolMiscMax);
    group->emulate_id = PROTOCOL_NO;
    group->host = onewire_host_alloc(&gpio_ibutton);
    group->heard = malloc(protocol_dict_get_max_data_size(group->dict));

    return group;
}

static void ibutton_protocol_group_misc_free(iButtonProtocolGroupMisc* group) {
    free(group->heard);
    onewire_host_free(group->host);
    protocol_dict_free(group->dict);
    free(group);
}

static size_t ibutton_protocol_group_misc_get_data_size(iButtonProtocolLocalId id) {
    furi_assert(id < iButtonProtocolMiscMax);
    return ibutton_protocols_misc[id]->base.data_size;
}

static bool ibutton_protocol_group_misc_get_id_by_name(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolLocalId* id,
    const char* name) {
    const ProtocolId found_id = protocol_dict_get_protocol_by_name(group->dict, name);

    if(found_id != PROTOCOL_NO) {
        *id = found_id;
        return true;
    }
    return false;
}

static uint32_t ibutton_protocol_group_misc_get_features(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolLocalId id) {
    UNUSED(group);
    furi_assert(id < iButtonProtocolMiscMax);

    return ibutton_write_targets_for_key_type(ibutton_protocols_misc[id]->blank_key_type) ?
               iButtonProtocolFeatureWriteId :
               0;
}

static const char* ibutton_protocol_group_misc_get_manufacturer(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolLocalId id) {
    return protocol_dict_get_manufacturer(group->dict, id);
}

static const char* ibutton_protocol_group_misc_get_name(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolLocalId id) {
    return protocol_dict_get_name(group->dict, id);
}

typedef struct {
    uint32_t last_dwt_value;
    FuriStreamBuffer* stream;
} iButtonReadContext;

static void ibutton_protocols_comparator_callback(bool level, void* context) {
    iButtonReadContext* read_context = context;

    uint32_t current_dwt_value = DWT->CYCCNT;

    LevelDuration data =
        level_duration_make(level, current_dwt_value - read_context->last_dwt_value);
    furi_stream_buffer_send(read_context->stream, &data, sizeof(LevelDuration), 0);

    read_context->last_dwt_value = current_dwt_value;
}

// Told each code the decoders recognise, with its data in group->heard; true stops the listening.
typedef bool (
    *iButtonMiscHeardCallback)(iButtonProtocolGroupMisc* group, ProtocolId id, void* context);

// Feeds the line, as the comparator senses it, to the decoders for up to timeout_ms. Leaves the
// iButton pin analog. Returns true if heard stopped it.
static bool ibutton_protocol_group_misc_listen(
    iButtonProtocolGroupMisc* group,
    uint32_t timeout_ms,
    iButtonMiscHeardCallback heard,
    void* context) {
    bool stopped = false;

    protocol_dict_decoders_start(group->dict);

    furi_hal_rfid_pins_reset();
    // pulldown pull pin, we sense the signal through the analog part of the RFID schematic
    furi_hal_rfid_pin_pull_pulldown();

    iButtonReadContext read_context = {
        .last_dwt_value = DWT->CYCCNT,
        .stream = furi_stream_buffer_alloc(sizeof(LevelDuration) * 512, 1),
    };

    furi_hal_rfid_comp_set_callback(ibutton_protocols_comparator_callback, &read_context);
    furi_hal_rfid_comp_start();

    const uint32_t tick_start = furi_get_tick();

    for(;;) {
        LevelDuration level;
        size_t ret = furi_stream_buffer_receive(
            read_context.stream, &level, sizeof(LevelDuration), timeout_ms);

        if((furi_get_tick() - tick_start) > timeout_ms) {
            break;
        }

        if(ret > 0) {
            ProtocolId decoded_index = protocol_dict_decoders_feed(
                group->dict, level_duration_get_level(level), level_duration_get_duration(level));

            if(decoded_index == PROTOCOL_NO) continue;

            protocol_dict_get_data(
                group->dict,
                decoded_index,
                group->heard,
                protocol_dict_get_data_size(group->dict, decoded_index));

            if(heard(group, decoded_index, context)) {
                stopped = true;
                break;
            }
        }
    }

    furi_hal_rfid_comp_stop();
    furi_hal_rfid_comp_set_callback(NULL, NULL);
    furi_hal_rfid_pins_reset();

    furi_stream_buffer_free(read_context.stream);

    return stopped;
}

// Never stops: a read keeps the last code it heard in its whole window
static bool ibutton_protocol_group_misc_any_heard(
    iButtonProtocolGroupMisc* group,
    ProtocolId id,
    void* context) {
    UNUSED(group);
    ProtocolId* last_id = context;
    *last_id = id;

    return false;
}

static bool ibutton_protocol_group_misc_detect(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolLocalId* id) {
    ProtocolId last_id = PROTOCOL_NO;
    ibutton_protocol_group_misc_listen(
        group, IBUTTON_MISC_READ_TIMEOUT, ibutton_protocol_group_misc_any_heard, &last_id);
    if(last_id == PROTOCOL_NO) return false;

    *id = last_id;
    return true;
}

static void ibutton_protocol_group_misc_read(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id) {
    memcpy(data, group->heard, protocol_dict_get_data_size(group->dict, id));
}

typedef struct {
    iButtonProtocolGroupMisc* group;
    ProtocolId id;
    const iButtonProtocolData* data;
} iButtonMiscExpectedCode;

static bool ibutton_protocol_group_misc_expected_heard(
    iButtonProtocolGroupMisc* group,
    ProtocolId id,
    void* context) {
    const iButtonMiscExpectedCode* expected = context;

    return id == expected->id &&
           memcmp(group->heard, expected->data, protocol_dict_get_data_size(group->dict, id)) == 0;
}

static bool ibutton_protocol_group_misc_hears_code(void* context) {
    iButtonMiscExpectedCode* expected = context;

    const bool heard = ibutton_protocol_group_misc_listen(
        expected->group,
        IBUTTON_MISC_HEAR_TIMEOUT,
        ibutton_protocol_group_misc_expected_heard,
        expected);
    if(!heard) FURI_LOG_W(TAG, "Written, but its code not heard");

    return heard;
}

static iButtonWriteTargetMask ibutton_protocol_group_misc_get_write_targets(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolLocalId id) {
    UNUSED(group);
    furi_assert(id < iButtonProtocolMiscMax);

    return ibutton_write_targets_for_key_type(ibutton_protocols_misc[id]->blank_key_type);
}

static bool ibutton_protocol_group_misc_write_id(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    const iButtonWriteTargetContext* write_ctx) {
    furi_assert(id < iButtonProtocolMiscMax);

    const iButtonProtocolMiscBase* protocol = ibutton_protocols_misc[id];

    // Before the bus is started, so a key the protocol refuses costs neither the settle nor a
    // moment of driving the line.
    if(protocol->is_writable && !protocol->is_writable(data)) return false;

    iButtonMiscExpectedCode expected = {.group = group, .id = id, .data = data};
    const iButtonWriteTargetRequest request = {
        .type = protocol->blank_key_type,
        .data = data,
        .targets = ibutton_write_targets_for_key_type(protocol->blank_key_type),
        .hears_code = ibutton_protocol_group_misc_hears_code,
        .context = &expected,
    };

    return ibutton_write_targets_write(group->host, &request, write_ctx);
}

static void ibutton_protocol_group_misc_emulate_callback(void* context) {
    iButtonProtocolGroupMisc* group = context;

    const LevelDuration level_duration =
        protocol_dict_encoder_yield(group->dict, group->emulate_id);

    furi_hal_ibutton_emulate_set_next(level_duration_get_duration(level_duration));
    furi_hal_ibutton_pin_write(level_duration_get_level(level_duration));
}

static void ibutton_protocol_group_misc_emulate_start(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id) {
    group->emulate_id = id;
    protocol_dict_set_data(group->dict, id, data, protocol_dict_get_data_size(group->dict, id));
    protocol_dict_encoder_start(group->dict, group->emulate_id);

    furi_hal_ibutton_pin_configure();
    furi_hal_ibutton_emulate_start(0, ibutton_protocol_group_misc_emulate_callback, group);
}

static void ibutton_protocol_group_misc_emulate_stop(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id) {
    UNUSED(group);
    UNUSED(data);
    UNUSED(id);
    furi_hal_ibutton_emulate_stop();
    furi_hal_ibutton_pin_reset();
}

static bool ibutton_protocol_group_misc_save(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    FlipperFormat* ff) {
    const size_t data_size = protocol_dict_get_data_size(group->dict, id);
    return flipper_format_write_hex(ff, IBUTTON_MISC_DATA_KEY_KEY_COMMON, data, data_size);
}

static bool ibutton_protocol_group_misc_load(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    uint32_t version,
    FlipperFormat* ff) {
    const size_t data_size = protocol_dict_get_data_size(group->dict, id);
    switch(version) {
    case 1:
    case 2:
        return flipper_format_read_hex(ff, IBUTTON_MISC_DATA_KEY_KEY_COMMON, data, data_size);
    default:
        return false;
    }
}

static void ibutton_protocol_group_misc_render_uid(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    FuriString* result) {
    const size_t data_size = protocol_dict_get_data_size(group->dict, id);
    protocol_dict_set_data(group->dict, id, data, data_size);
    protocol_dict_render_uid(group->dict, result, id);
}

static void ibutton_protocol_group_misc_render_data(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    FuriString* result) {
    const size_t data_size = protocol_dict_get_data_size(group->dict, id);
    protocol_dict_set_data(group->dict, id, data, data_size);
    protocol_dict_render_data(group->dict, result, id);
}

static void ibutton_protocol_group_misc_render_brief_data(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    FuriString* result) {
    const size_t data_size = protocol_dict_get_data_size(group->dict, id);
    protocol_dict_set_data(group->dict, id, data, data_size);
    protocol_dict_render_brief_data(group->dict, result, id);
}

static void ibutton_protocol_group_misc_render_error(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    FuriString* result) {
    UNUSED(group);
    furi_assert(id < iButtonProtocolMiscMax);

    const iButtonProtocolMiscBase* protocol = ibutton_protocols_misc[id];
    if(protocol->render_error) protocol->render_error(result, data);
}

static bool ibutton_protocol_group_misc_is_valid(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id) {
    UNUSED(group);
    furi_assert(id < iButtonProtocolMiscMax);

    const iButtonProtocolMiscBase* protocol = ibutton_protocols_misc[id];
    return protocol->is_valid ? protocol->is_valid(data) : true;
}

static bool ibutton_protocol_group_misc_is_writable(
    iButtonProtocolGroupMisc* group,
    const iButtonProtocolData* data,
    iButtonProtocolLocalId id) {
    UNUSED(group);
    furi_assert(id < iButtonProtocolMiscMax);

    const iButtonProtocolMiscBase* protocol = ibutton_protocols_misc[id];
    return protocol->is_writable ? protocol->is_writable(data) : true;
}

static void ibutton_protocol_group_misc_get_editable_data(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id,
    iButtonEditableData* editable) {
    editable->ptr = data;
    editable->size = protocol_dict_get_data_size(group->dict, id);
}

static void ibutton_protocol_group_misc_apply_edits(
    iButtonProtocolGroupMisc* group,
    iButtonProtocolData* data,
    iButtonProtocolLocalId id) {
    const size_t data_size = protocol_dict_get_data_size(group->dict, id);
    protocol_dict_set_data(group->dict, id, data, data_size);
}

const iButtonProtocolGroupBase ibutton_protocol_group_misc = {
    .protocol_count = iButtonProtocolMiscMax,

    .alloc = (iButtonProtocolGroupAllocFunc)ibutton_protocol_group_misc_alloc,
    .free = (iButtonProtocolGroupFreeFunc)ibutton_protocol_group_misc_free,

    .get_data_size = ibutton_protocol_group_misc_get_data_size,
    .get_id_by_name = (iButtonProtocolGroupGetIdFunc)ibutton_protocol_group_misc_get_id_by_name,
    .get_features = (iButtonProtocolGroupGetFeaturesFunc)ibutton_protocol_group_misc_get_features,

    .get_manufacturer =
        (iButtonProtocolGroupGetStringFunc)ibutton_protocol_group_misc_get_manufacturer,
    .get_name = (iButtonProtocolGroupGetStringFunc)ibutton_protocol_group_misc_get_name,

    .detect = (iButtonProtocolGroupDetectFunc)ibutton_protocol_group_misc_detect,
    .read = (iButtonProtocolGroupApplyFunc)ibutton_protocol_group_misc_read,
    .get_write_targets =
        (iButtonProtocolGroupGetTargetsFunc)ibutton_protocol_group_misc_get_write_targets,
    .write_id = (iButtonProtocolGroupWriteIdFunc)ibutton_protocol_group_misc_write_id,
    .write_copy = NULL,

    .emulate_start = (iButtonProtocolGroupApplyFunc)ibutton_protocol_group_misc_emulate_start,
    .emulate_stop = (iButtonProtocolGroupApplyFunc)ibutton_protocol_group_misc_emulate_stop,

    .save = (iButtonProtocolGroupSaveFunc)ibutton_protocol_group_misc_save,
    .load = (iButtonProtocolGroupLoadFunc)ibutton_protocol_group_misc_load,

    .render_uid = (iButtonProtocolGroupRenderFunc)ibutton_protocol_group_misc_render_uid,
    .render_data = (iButtonProtocolGroupRenderFunc)ibutton_protocol_group_misc_render_data,
    .render_brief_data =
        (iButtonProtocolGroupRenderFunc)ibutton_protocol_group_misc_render_brief_data,
    .render_error = (iButtonProtocolGroupRenderFunc)ibutton_protocol_group_misc_render_error,

    .is_valid = (iButtonProtocolGroupIsValidFunc)ibutton_protocol_group_misc_is_valid,
    .is_writable = (iButtonProtocolGroupIsWritableFunc)ibutton_protocol_group_misc_is_writable,
    .get_editable_data =
        (iButtonProtocolGroupGetDataFunc)ibutton_protocol_group_misc_get_editable_data,
    .apply_edits = (iButtonProtocolGroupApplyFunc)ibutton_protocol_group_misc_apply_edits,
};
