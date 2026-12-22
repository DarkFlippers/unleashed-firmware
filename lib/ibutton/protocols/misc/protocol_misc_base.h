#pragma once

#include <toolbox/protocols/protocol.h>

#include "../protocol_common_i.h"
#include "../blanks/blank.h"

/**
 * Check the protocol's own redundancy in a key's data.
 *
 * @param data  Protocol data, `base.data_size` bytes.
 *
 * @returns true if the data is a code the protocol could have produced.
 */
typedef bool (*iButtonProtocolMiscIsValidFunc)(const iButtonProtocolData* data);

/**
 * Explain to the user why is_valid() rejected the data.
 *
 * @param result  String to append the explanation to.
 * @param data    Protocol data, `base.data_size` bytes.
 */
typedef void (
    *iButtonProtocolMiscRenderErrorFunc)(FuriString* result, const iButtonProtocolData* data);

typedef struct {
    /** Generic part, used for decoding, encoding and rendering. */
    const ProtocolBase base;

    /** How blanks are asked to carry the key: any blank with a writer for it is tried. */
    const iButtonBlankKeyType blank_key_type;

    /** Also decides whether a blank may be written. NULL means "every value is valid". */
    const iButtonProtocolMiscIsValidFunc is_valid;

    /** NULL means "nothing to explain", as for a protocol with no redundancy. */
    const iButtonProtocolMiscRenderErrorFunc render_error;
} iButtonProtocolMiscBase;
