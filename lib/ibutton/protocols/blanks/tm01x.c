#include "tm01x.h"

#include <furi.h>
#include <bit_lib/bit_lib.h>
#include <string.h>

#include "../misc/protocol_cyfral.h"

/*
 * A TM01x blank accepts a Dallas ID, a Cyfral code and a Metakom code.
 *
 * A Dallas ID is written as raw ROM bytes and is never finalized: no finalize
 * command is known for it.
 *
 * Cyfral and Metakom are written as a 36-bit frame with a 4-bit prefix and are
 * finalized into the matching mode. The frame is read back and compared before
 * the blank is finalized, so a blank that fails verification stays writable.
 * A finalized blank stops answering 1-Wire, so it cannot be written again until
 * its Cyfral or Metakom flag is cleared.
 */

// Commands for TM01x
#define TM01X_CMD_WRITE_FLAG 0xC1
#define TM01X_CMD_WRITE_ROM  0xC5
#define TM01X_CMD_READ_ROM   0x33

#define TM01X_CMD_FINALIZE_CYFRAL  0xCA
#define TM01X_CMD_FINALIZE_METAKOM 0xCB

// Number of bits programmed into a Cyfral or Metakom blank
#define TM01X_FRAME_BIT_COUNT 36U

// Number of ROM bytes that carry the data of a Cyfral or Metakom frame
#define TM01X_FRAME_DATA_BYTES 5U

// Timings measured with a logic analyzer on a TM01A blank, see the write-protocol
// breakdown at
// https://domofon-master2009.narod.ru/publ/logicheskij_analizator_i_primer_ego_primenenija_dlja_issledovanija_protokola_zapisi_zagotovki_tm_01/1-1-0-16

// 5 ms pause after each bit to let the blank complete the write
#define TM01X_BIT_DELAY_US        5000
#define TM01X_WRITE_FLAG_DELAY_US 5000
// Pause after the blank is switched into the target mode
#define TM01X_FINALIZE_DELAY_US   10000

typedef struct {
    uint8_t frame_prefix;
    uint8_t finalize_command;
} Tm01xFrameInfo;

/** 36-bit frames a TM01x blank accepts. A Dallas ID is not one. */
static const Tm01xFrameInfo tm01x_frames[iButtonBlankKeyTypeMax] = {
    [iButtonBlankKeyTypeCyfral] =
        {.frame_prefix = 0x01U, .finalize_command = TM01X_CMD_FINALIZE_CYFRAL},
    [iButtonBlankKeyTypeMetakom] =
        {.frame_prefix = 0x02U, .finalize_command = TM01X_CMD_FINALIZE_METAKOM},
};

/** Get a bit of the write stream: Cyfral and Metakom data is programmed inverted, MSB first. */
static bool tm01x_frame_bit(const uint8_t rom[IBUTTON_BLANK_ROM_SIZE], size_t bit_index) {
    return !bit_lib_get_bit(rom, bit_index);
}

/** The 32 code bits of the frame, most significant bit first, in the order they go on the wire. */
static uint32_t tm01x_frame_code(iButtonBlankKeyType type, const uint8_t* data) {
    if(type == iButtonBlankKeyTypeCyfral) {
        uint16_t code;
        memcpy(&code, data, sizeof(code));
        // The encoder yields the code in the order the emulated device sends it, least
        // significant bit first
        return bit_lib_reverse_32_fast(protocol_cyfral_encode(code));
    }

    uint32_t code;
    memcpy(&code, data, sizeof(code));
    return code;
}

void tm01x_make_image(
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE],
    iButtonBlankKeyType type,
    const uint8_t* data) {
    furi_check(type < iButtonBlankKeyTypeMax);
    const uint8_t prefix = tm01x_frames[type].frame_prefix;
    furi_check(prefix); // a Dallas ID has no frame
    const uint32_t code = tm01x_frame_code(type, data);

    rom[0] = (uint8_t)(((prefix & 0x0F) << 4) | (code >> 28));
    rom[1] = (uint8_t)(code >> 20);
    rom[2] = (uint8_t)(code >> 12);
    rom[3] = (uint8_t)(code >> 4);
    rom[4] = (uint8_t)((code & 0x0F) << 4);
    rom[5] = 0;
    rom[6] = 0;
    rom[7] = 0;
}

/**
 * Convert ROM data read back from a blank into the representation
 * tm01x_make_image() produces.
 *
 * Only the inversion is a chip convention: the frame is kept in the order it was
 * shifted in. The per-byte reversal comes from the two transfer directions - the
 * write path shifts the image out MSB-first, while onewire_host_read() assembles
 * each byte LSB-first - so a plain read yields inverted, bit-reversed bytes. This
 * function restores the original image in place.
 */
static void tm01x_normalize_read(uint8_t rom[IBUTTON_BLANK_ROM_SIZE]) {
    for(size_t i = 0; i < TM01X_FRAME_DATA_BYTES; ++i) {
        rom[i] = (uint8_t)~bit_lib_reverse_8_fast(rom[i]);
    }

    // Only the upper nibble of the last byte is programmed
    rom[4] &= 0xF0;
    rom[5] = 0;
    rom[6] = 0;
    rom[7] = 0;
}

static void tm01x_write_byte(OneWireHost* host, uint8_t value) {
    // Dallas data is programmed least significant bit first, while
    // bit_lib_get_bit() counts bits from the most significant one
    for(int bit_index = 7; bit_index >= 0; --bit_index) {
        onewire_host_write_bit(host, bit_lib_get_bit(&value, bit_index));
        furi_delay_us(TM01X_BIT_DELAY_US);
    }
}

/** Set the TM01x timings and arm the blank for a ROM write. */
static bool tm01x_begin_write(OneWireHost* host) {
    onewire_host_set_timings_tm01x(host);

    if(!onewire_host_reset(host)) {
        return false;
    }

    onewire_host_write(host, TM01X_CMD_WRITE_FLAG);
    onewire_host_write_bit(host, true);
    furi_delay_us(TM01X_WRITE_FLAG_DELAY_US);

    onewire_host_reset(host);
    onewire_host_write(host, TM01X_CMD_WRITE_ROM);

    return true;
}

static bool
    tm01x_read_and_verify_dallas(OneWireHost* host, const uint8_t* data, size_t data_size) {
    if(!onewire_host_reset(host)) {
        return false;
    }

    onewire_host_write(host, TM01X_CMD_READ_ROM);

    for(size_t i = 0; i < data_size; ++i) {
        if(data[i] != onewire_host_read(host)) {
            return false;
        }
    }

    return true;
}

static bool
    tm01x_read_and_verify_frame(OneWireHost* host, const uint8_t expected[IBUTTON_BLANK_ROM_SIZE]) {
    if(!onewire_host_reset(host)) {
        return false;
    }

    onewire_host_write(host, TM01X_CMD_READ_ROM);

    uint8_t actual[IBUTTON_BLANK_ROM_SIZE];
    onewire_host_read_bytes(host, actual, IBUTTON_BLANK_ROM_SIZE);
    tm01x_normalize_read(actual);

    return memcmp(actual, expected, sizeof(actual)) == 0;
}

static bool tm01x_write_frame(OneWireHost* host, iButtonBlankKeyType type, const uint8_t* data) {
    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];
    tm01x_make_image(rom, type, data);

    if(!tm01x_begin_write(host)) {
        return false;
    }

    for(size_t bit_index = 0; bit_index < TM01X_FRAME_BIT_COUNT; ++bit_index) {
        onewire_host_write_bit(host, tm01x_frame_bit(rom, bit_index));
        furi_delay_us(TM01X_BIT_DELAY_US);
    }

    // A finalized blank no longer answers 0x33, so the data has to be verified
    // before the blank is finalized
    if(!tm01x_read_and_verify_frame(host, rom)) {
        return false;
    }

    // CA/CB + a 1 bit sets the Cyfral or Metakom flag; the same command + a 0 bit clears it
    onewire_host_reset(host);
    onewire_host_write(host, tm01x_frames[type].finalize_command);
    onewire_host_write_bit(host, true);
    furi_delay_us(TM01X_FINALIZE_DELAY_US);

    return true;
}

static bool tm01x_write_rom(OneWireHost* host, const uint8_t* data, size_t data_size) {
    if(!tm01x_begin_write(host)) {
        return false;
    }

    for(size_t i = 0; i < data_size; ++i) {
        tm01x_write_byte(host, data[i]);
    }

    return tm01x_read_and_verify_dallas(host, data, data_size);
}

static bool tm01x_write_dallas(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(write_ctx);

    FURI_CRITICAL_ENTER();
    const bool success = tm01x_write_rom(host, data, IBUTTON_BLANK_ROM_SIZE);
    FURI_CRITICAL_EXIT();

    return success;
}

static bool tm01x_write_cyfral(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(write_ctx);

    FURI_CRITICAL_ENTER();
    const bool success = tm01x_write_frame(host, iButtonBlankKeyTypeCyfral, data);
    FURI_CRITICAL_EXIT();

    return success;
}

static bool tm01x_write_metakom(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(write_ctx);

    FURI_CRITICAL_ENTER();
    const bool success = tm01x_write_frame(host, iButtonBlankKeyTypeMetakom, data);
    FURI_CRITICAL_EXIT();

    return success;
}

const iButtonBlank ibutton_blank_tm01x = {
    .name = "TM01x",
    .enabled_by_default = true,
    .write =
        {
            [iButtonBlankKeyTypeDallas] = tm01x_write_dallas,
            [iButtonBlankKeyTypeCyfral] = tm01x_write_cyfral,
            [iButtonBlankKeyTypeMetakom] = tm01x_write_metakom,
        },
};
