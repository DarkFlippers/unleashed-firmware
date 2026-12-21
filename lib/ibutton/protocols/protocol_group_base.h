#pragma once

#include <stdbool.h>
#include <flipper_format.h>

#include "protocol_common_i.h"

#include "../ibutton_write_targets.h"

typedef void iButtonProtocolGroupData;
typedef int32_t iButtonProtocolGroupId;

typedef iButtonProtocolGroupData* (*iButtonProtocolGroupAllocFunc)(void);

typedef void (*iButtonProtocolGroupFreeFunc)(iButtonProtocolGroupData*);

typedef void (*iButtonProtocolGroupRenderFunc)(
    iButtonProtocolGroupData*,
    const iButtonProtocolData*,
    iButtonProtocolLocalId,
    FuriString*);

typedef bool (*iButtonProtocolGroupIsValidFunc)(
    iButtonProtocolGroupData*,
    const iButtonProtocolData*,
    iButtonProtocolLocalId);

/**
 * Check whether the protocol can program the data into a blank.
 *
 * Deliberately not is_valid(): the two ask different questions. A Dallas ROM whose CRC
 * does not match is still something a blank can carry, and writing one is a thing people
 * do on purpose, while a Metakom frame with odd parity is not a frame at all.
 */
typedef bool (*iButtonProtocolGroupIsWritableFunc)(
    iButtonProtocolGroupData*,
    const iButtonProtocolData*,
    iButtonProtocolLocalId);

typedef void (*iButtonProtocolGroupGetDataFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolData*,
    iButtonProtocolLocalId,
    iButtonEditableData*);

typedef void (*iButtonProtocolGroupApplyFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolData*,
    iButtonProtocolLocalId);

typedef size_t (*iButtonProtocolGroupGetSizeFunc)(iButtonProtocolLocalId);

typedef uint32_t (
    *iButtonProtocolGroupGetFeaturesFunc)(iButtonProtocolGroupData*, iButtonProtocolLocalId);

typedef const char* (
    *iButtonProtocolGroupGetStringFunc)(iButtonProtocolGroupData*, iButtonProtocolLocalId);

typedef bool (*iButtonProtocolGroupGetIdFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolLocalId*,
    const char*);

/**
 * Look for a key on the reader and tell its protocol.
 *
 * Once it returns true, read() must follow: it takes the data, into a zeroed buffer of the size the
 * protocol needs, and leaves the reader idle.
 */
typedef bool (*iButtonProtocolGroupDetectFunc)(iButtonProtocolGroupData*, iButtonProtocolLocalId*);

/** False if the key was gone before it was read; data it sent with an error still counts as read. */
typedef bool (*iButtonProtocolGroupReadFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolData*,
    iButtonProtocolLocalId);

typedef bool (*iButtonProtocolGroupWriteFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolData*,
    iButtonProtocolLocalId);

typedef iButtonWriteTargetMask (
    *iButtonProtocolGroupGetTargetsFunc)(iButtonProtocolGroupData*, iButtonProtocolLocalId);

typedef bool (*iButtonProtocolGroupWriteIdFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolData*,
    iButtonProtocolLocalId,
    const iButtonWriteTargetContext*);

typedef bool (*iButtonProtocolGroupSaveFunc)(
    iButtonProtocolGroupData*,
    const iButtonProtocolData*,
    iButtonProtocolLocalId,
    FlipperFormat*);

typedef bool (*iButtonProtocolGroupLoadFunc)(
    iButtonProtocolGroupData*,
    iButtonProtocolData*,
    iButtonProtocolLocalId,
    uint32_t,
    FlipperFormat*);

typedef struct {
    const uint32_t protocol_count;

    iButtonProtocolGroupAllocFunc alloc;
    iButtonProtocolGroupFreeFunc free;

    iButtonProtocolGroupGetSizeFunc get_data_size;
    iButtonProtocolGroupGetIdFunc get_id_by_name;
    iButtonProtocolGroupGetFeaturesFunc get_features;

    iButtonProtocolGroupGetStringFunc get_manufacturer;
    iButtonProtocolGroupGetStringFunc get_name;

    iButtonProtocolGroupDetectFunc detect;
    iButtonProtocolGroupReadFunc read;
    iButtonProtocolGroupGetTargetsFunc get_write_targets;

    iButtonProtocolGroupWriteIdFunc write_id;
    iButtonProtocolGroupWriteFunc write_copy;

    iButtonProtocolGroupApplyFunc emulate_start;
    iButtonProtocolGroupApplyFunc emulate_stop;

    iButtonProtocolGroupSaveFunc save;
    iButtonProtocolGroupLoadFunc load;

    iButtonProtocolGroupRenderFunc render_uid;
    iButtonProtocolGroupRenderFunc render_data;
    iButtonProtocolGroupRenderFunc render_brief_data;
    iButtonProtocolGroupRenderFunc render_error;

    iButtonProtocolGroupIsValidFunc is_valid;
    iButtonProtocolGroupIsWritableFunc is_writable;
    iButtonProtocolGroupGetDataFunc get_editable_data;

    iButtonProtocolGroupApplyFunc apply_edits;
} iButtonProtocolGroupBase;
