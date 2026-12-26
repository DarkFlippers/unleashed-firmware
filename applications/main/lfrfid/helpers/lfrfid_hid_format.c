#include "lfrfid_hid_format.h"

#include <bit_lib/bit_lib.h>

// The Generic HIDProx data is the 44 bits between the frame preambles: a size
// header, then the Wiegand frame right-aligned. 37-bit frames carry no header,
// shorter ones set bit 6 and a 1 right before the frame.
#define HID_FIELD_BIT_SIZE     (44)
#define HID_FIELD_SHORT_FLAG   (6)
#define HID_FRAME_BIT_SIZE_MAX (37)

// The Generic HIDExt data: 92 bits with the long format id first, the frame right-aligned
// and a 1 right before it
#define HID_EX_FIELD_BIT_SIZE  (92)
#define HID_EX_FIELD_DATA_SIZE (12)
#define HID_EX_FORMAT_ID       (0x9E)

#define HID_FRAME_DATA_SIZE (6) // of the longest format

// The most characters that fit the 124 px a scrolling text has, whatever the digits
#define HID_LINE_LENGTH_MAX (23)

struct LfRfidHidFormat {
    const char* name; // as shown to the user, e.g. "H10304"
    uint8_t bit_size; // Wiegand frame length
    uint8_t fc_position; // facility code bit index in the frame, msb first
    uint8_t fc_size; // facility code bits, 0 for a format without one
    uint8_t cn_position; // card number bit index in the frame, msb first
    uint8_t cn_size; // card number bits
    void (*set_parity)(uint8_t* frame); // fill in the parity bits of a frame
};

// The bit that makes a run of bits even, i.e. 1 when it holds an odd count of ones
static bool
    lfrfid_hid_format_even_parity_bit(const uint8_t* frame, uint8_t position, uint8_t size) {
    return bit_lib_test_parity_32(bit_lib_get_bits_32(frame, position, size), BitLibParityEven);
}

// H10302 and H10304: even parity over bits 1-18, odd parity over bits 18-35
static void lfrfid_hid_format_37_set_parity(uint8_t* frame) {
    bit_lib_set_bit(frame, 0, lfrfid_hid_format_even_parity_bit(frame, 1, 18));
    bit_lib_set_bit(frame, 36, !lfrfid_hid_format_even_parity_bit(frame, 18, 18));
}

// AMAG S10401 (PointGuard MDI): even parity over bits 1-17, odd parity over bits 18-35.
// Proxmark3's MDI37 has even parity over bits 1-18, which badges with bit 18 set fail.
// The facility code is 6 bits at bit 1: the vendor's range is 0-63, and cards with FC 42
// read back in order.
static void lfrfid_hid_format_s10401_set_parity(uint8_t* frame) {
    bit_lib_set_bit(frame, 0, lfrfid_hid_format_even_parity_bit(frame, 1, 17));
    bit_lib_set_bit(frame, 36, !lfrfid_hid_format_even_parity_bit(frame, 18, 18));
}

// H10306: even parity over bits 1-16, odd parity over bits 17-32
static void lfrfid_hid_format_h10306_set_parity(uint8_t* frame) {
    bit_lib_set_bit(frame, 0, lfrfid_hid_format_even_parity_bit(frame, 1, 16));
    bit_lib_set_bit(frame, 33, !lfrfid_hid_format_even_parity_bit(frame, 17, 16));
}

// Corporate 1000 parity runs over two of every three bits, first and last included
static bool lfrfid_hid_format_c1000_parity_bit(const uint8_t* frame, uint8_t first, uint8_t last) {
    bool parity = false;
    for(uint8_t i = first; i < last; i += 3) {
        parity ^= bit_lib_get_bit(frame, i) ^ bit_lib_get_bit(frame, i + 1);
    }
    return parity;
}

// Corporate 1000 35-bit: bit 1 is even parity over 22 bits, bit 34 odd parity over
// another 22 and bit 0 odd parity over all of bits 1-34, so it is set last
static void lfrfid_hid_format_c1000_35_set_parity(uint8_t* frame) {
    bit_lib_set_bit(frame, 1, lfrfid_hid_format_c1000_parity_bit(frame, 2, 33));
    bit_lib_set_bit(frame, 34, !lfrfid_hid_format_c1000_parity_bit(frame, 1, 32));
    bit_lib_set_bit(
        frame,
        0,
        !(lfrfid_hid_format_even_parity_bit(frame, 1, 17) ^
          lfrfid_hid_format_even_parity_bit(frame, 18, 17)));
}

// Corporate 1000 48-bit: the same, bits 1 and 47 over 30 bits each and bit 0 over bits 1-47
static void lfrfid_hid_format_c1000_48_set_parity(uint8_t* frame) {
    bit_lib_set_bit(frame, 1, lfrfid_hid_format_c1000_parity_bit(frame, 3, 46));
    bit_lib_set_bit(frame, 47, !lfrfid_hid_format_c1000_parity_bit(frame, 2, 45));
    bit_lib_set_bit(
        frame,
        0,
        !(lfrfid_hid_format_even_parity_bit(frame, 1, 24) ^
          lfrfid_hid_format_even_parity_bit(frame, 25, 23)));
}

// Formats sharing a frame length go most common first, that is the order they are listed in
static const LfRfidHidFormat lfrfid_hid_formats[] = {
    {
        .name = "H10304",
        .bit_size = 37,
        .fc_position = 1,
        .fc_size = 16,
        .cn_position = 17,
        .cn_size = 19,
        .set_parity = lfrfid_hid_format_37_set_parity,
    },
    {
        .name = "H10302",
        .bit_size = 37,
        .fc_position = 0,
        .fc_size = 0,
        .cn_position = 1,
        .cn_size = 35,
        .set_parity = lfrfid_hid_format_37_set_parity,
    },
    {
        .name = "S10401",
        .bit_size = 37,
        .fc_position = 1,
        .fc_size = 6,
        .cn_position = 7,
        .cn_size = 29,
        .set_parity = lfrfid_hid_format_s10401_set_parity,
    },
    {
        .name = "H10306",
        .bit_size = 34,
        .fc_position = 1,
        .fc_size = 16,
        .cn_position = 17,
        .cn_size = 16,
        .set_parity = lfrfid_hid_format_h10306_set_parity,
    },
    {
        .name = "Corp1000-35",
        .bit_size = 35,
        .fc_position = 2,
        .fc_size = 12,
        .cn_position = 14,
        .cn_size = 20,
        .set_parity = lfrfid_hid_format_c1000_35_set_parity,
    },
    {
        .name = "Corp1000-48",
        .bit_size = 48,
        .fc_position = 2,
        .fc_size = 22,
        .cn_position = 24,
        .cn_size = 23,
        .set_parity = lfrfid_hid_format_c1000_48_set_parity,
    },
};

_Static_assert(
    COUNT_OF(lfrfid_hid_formats) == LFRFID_HID_FORMAT_COUNT,
    "LFRFID_HID_FORMAT_COUNT does not match lfrfid_hid_formats");

const LfRfidHidFormat* lfrfid_hid_format_get(size_t index) {
    return index < COUNT_OF(lfrfid_hid_formats) ? &lfrfid_hid_formats[index] : NULL;
}

const char* lfrfid_hid_format_get_name(const LfRfidHidFormat* format) {
    furi_check(format);
    return format->name;
}

ProtocolId lfrfid_hid_format_get_protocol(const LfRfidHidFormat* format) {
    furi_check(format);
    return format->bit_size > HID_FRAME_BIT_SIZE_MAX ? LFRFIDProtocolHidExGeneric :
                                                       LFRFIDProtocolHidGeneric;
}

bool lfrfid_hid_format_has_facility_code(const LfRfidHidFormat* format) {
    furi_check(format);
    return format->fc_size != 0;
}

uint64_t lfrfid_hid_format_get_facility_code_max(const LfRfidHidFormat* format) {
    furi_check(format);
    return (1ULL << format->fc_size) - 1;
}

uint64_t lfrfid_hid_format_get_card_number_max(const LfRfidHidFormat* format) {
    furi_check(format);
    return (1ULL << format->cn_size) - 1;
}

static uint8_t lfrfid_hid_format_field_size(const LfRfidHidFormat* format) {
    return format->bit_size > HID_FRAME_BIT_SIZE_MAX ? HID_EX_FIELD_BIT_SIZE : HID_FIELD_BIT_SIZE;
}

static void
    lfrfid_hid_format_set_bits(uint8_t* frame, uint8_t position, uint64_t value, uint8_t size) {
    uint8_t bytes[sizeof(uint64_t)];
    bit_lib_num_to_bytes_be(value, sizeof(bytes), bytes);
    bit_lib_copy_bits(frame, position, size, bytes, sizeof(bytes) * 8 - size);
}

void lfrfid_hid_format_encode(
    const LfRfidHidFormat* format,
    uint64_t fc,
    uint64_t cn,
    uint8_t* data) {
    furi_check(format);
    furi_check(data);

    uint8_t frame[HID_FRAME_DATA_SIZE] = {0};
    lfrfid_hid_format_set_bits(frame, format->fc_position, fc, format->fc_size);
    lfrfid_hid_format_set_bits(frame, format->cn_position, cn, format->cn_size);
    format->set_parity(frame);

    const uint8_t field_size = lfrfid_hid_format_field_size(format);
    const uint8_t frame_position = field_size - format->bit_size;

    memset(data, 0, field_size / 8 + 1);
    if(format->bit_size > HID_FRAME_BIT_SIZE_MAX) {
        data[0] = HID_EX_FORMAT_ID;
    } else if(format->bit_size < HID_FRAME_BIT_SIZE_MAX) {
        bit_lib_set_bit(data, HID_FIELD_SHORT_FLAG, 1);
    }
    if(format->bit_size != HID_FRAME_BIT_SIZE_MAX) {
        bit_lib_set_bit(data, frame_position - 1, 1);
    }
    bit_lib_copy_bits(data, frame_position, format->bit_size, frame, 0);
}

static bool lfrfid_hid_format_decode(
    const LfRfidHidFormat* format,
    const uint8_t* data,
    uint64_t* fc,
    uint64_t* cn) {
    const uint8_t field_size = lfrfid_hid_format_field_size(format);
    const uint8_t frame_position = field_size - format->bit_size;
    *fc = format->fc_size ?
              bit_lib_get_bits_64(data, frame_position + format->fc_position, format->fc_size) :
              0;
    *cn = bit_lib_get_bits_64(data, frame_position + format->cn_position, format->cn_size);

    // the two numbers and the parity cover the whole frame, so data of this format is what
    // they encode to
    uint8_t expected[HID_EX_FIELD_DATA_SIZE];
    lfrfid_hid_format_encode(format, *fc, *cn, expected);
    const uint8_t last = field_size / 8; // the field ends in the middle of this byte
    return memcmp(expected, data, last) == 0 && expected[last] == (data[last] & 0xF0);
}

void lfrfid_hid_format_render(ProtocolId protocol_id, const uint8_t* data, FuriString* result) {
    furi_check(data);
    furi_check(result);

    // A 37-bit frame fits H10304 and H10302 alike, and S10401 whenever bit 18 is clear,
    // so every match is listed and the ones after the first are marked as alternatives
    size_t matched = 0;
    for(size_t i = 0; i < COUNT_OF(lfrfid_hid_formats); i++) {
        const LfRfidHidFormat* format = &lfrfid_hid_formats[i];
        uint64_t fc;
        uint64_t cn;
        if(lfrfid_hid_format_get_protocol(format) != protocol_id ||
           !lfrfid_hid_format_decode(format, data, &fc, &cn)) {
            continue;
        }

        const size_t line_start = furi_string_size(result) + 1;
        furi_string_cat_printf(result, "\n%s%s: ", matched ? "or " : "", format->name);
        const size_t separator = furi_string_size(result) - 1;
        if(format->fc_size) {
            furi_string_cat_printf(result, "FC %lu ", (uint32_t)fc);
        }
        furi_string_cat_printf(result, "Card %llu", cn);

        // the screen breaks a long line in the middle of a number
        if(furi_string_size(result) - line_start > HID_LINE_LENGTH_MAX) {
            furi_string_set_char(result, separator, '\n');
        }
        matched++;
    }
}
