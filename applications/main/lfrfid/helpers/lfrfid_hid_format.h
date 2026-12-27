/** @file lfrfid_hid_format.h
 *
 * The well-known HID Proximity Wiegand formats, read out of and packed into the data of the
 * firmware's Generic HIDProx protocol, or of Generic HIDExt for the 48-bit one.
 */

#pragma once

#include <furi.h>
#include <toolbox/protocols/protocol_dict.h>
#include <lfrfid/protocols/lfrfid_protocols.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LfRfidHidFormat LfRfidHidFormat;

/** Number of formats known */
#define LFRFID_HID_FORMAT_COUNT (6)

/** A format by index, NULL past the end. */
const LfRfidHidFormat* lfrfid_hid_format_get(size_t index);

/** The format's name as shown to the user, e.g. "H10304". */
const char* lfrfid_hid_format_get_name(const LfRfidHidFormat* format);

/** The protocol that carries the format, Generic HIDProx or Generic HIDExt. */
ProtocolId lfrfid_hid_format_get_protocol(const LfRfidHidFormat* format);

/** Whether the format carries a facility code. */
bool lfrfid_hid_format_has_facility_code(const LfRfidHidFormat* format);

/** Largest facility code the format holds, 0 for a format without one. */
uint64_t lfrfid_hid_format_get_facility_code_max(const LfRfidHidFormat* format);

/** Largest card number the format holds. */
uint64_t lfrfid_hid_format_get_card_number_max(const LfRfidHidFormat* format);

/** Pack a facility code and card number, each masked to the format's width, into the data
 * of the format's protocol. */
void lfrfid_hid_format_encode(
    const LfRfidHidFormat* format,
    uint64_t fc,
    uint64_t cn,
    uint8_t* data);

/** Append "NAME: FC x Card y" to result for every format of the protocol the data matches,
 * the second and later ones as "or NAME: ...". The numbers go on a line of their own when the
 * line might not fit the screen. */
void lfrfid_hid_format_render(ProtocolId protocol_id, const uint8_t* data, FuriString* result);

#ifdef __cplusplus
}
#endif
