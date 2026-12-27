#include "iso15693_parser.h"

#include <toolbox/bit_buffer.h>

#include <furi/furi.h>
#include <stm32wbxx.h>

#define ISO15693_PARSER_SIGNAL_READER_BUFF_SIZE (2)
#define ISO15693_PARSER_BITRATE_F64MHZ          (603U)

// signal_reader samples mid-slot (9.44 us) and hands over 8 samples at once: 7.5 slots after a
// SOF began, 3.5 after an EOF (4 slots) ended
#define ISO15693_PARSER_SLOT_CYCLES        (ISO15693_PARSER_BITRATE_F64MHZ + 1U)
#define ISO15693_PARSER_SOF_START_LAG      (ISO15693_PARSER_SLOT_CYCLES * 15U / 2U)
#define ISO15693_PARSER_EOF_END_LAG        (ISO15693_PARSER_SLOT_CYCLES * 7U / 2U)
// A lone EOF is sampled from its pulse on, 2 slots into it
#define ISO15693_PARSER_LONE_EOF_START_LAG (ISO15693_PARSER_SLOT_CYCLES * 19U / 2U)
#define ISO15693_PARSER_LONE_EOF_END_LAG   (ISO15693_PARSER_SLOT_CYCLES * 11U / 2U)

typedef enum {
    Iso15693ParserStateParseSoF,
    Iso15693ParserStateParseFrame,
    Iso15693ParserStateFail,
} Iso15693ParserState;

typedef enum {
    Iso15693ParserMode1OutOf4,
    Iso15693ParserMode1OutOf256,
} Iso15693ParserMode;

struct Iso15693Parser {
    Iso15693ParserState state;
    Iso15693ParserMode mode;
    bool detect_mode;

    SignalReader* signal_reader;

    uint8_t next_byte;
    uint8_t next_byte_part;
    bool pulse_found;

    BitBuffer* parsed_frame;
    bool eof_received;
    uint32_t frame_start;
    uint32_t frame_end;

    Iso15693ParserCallback callback;
    void* context;
};

Iso15693Parser* iso15693_parser_alloc(const GpioPin* pin, size_t max_frame_size) {
    Iso15693Parser* instance = malloc(sizeof(Iso15693Parser));
    instance->detect_mode = true;
    instance->parsed_frame = bit_buffer_alloc(max_frame_size);

    instance->signal_reader = signal_reader_alloc(pin, ISO15693_PARSER_SIGNAL_READER_BUFF_SIZE);
    signal_reader_set_sample_rate(
        instance->signal_reader, SignalReaderTimeUnit64Mhz, ISO15693_PARSER_BITRATE_F64MHZ);
    signal_reader_set_pull(instance->signal_reader, GpioPullDown);
    signal_reader_set_polarity(instance->signal_reader, SignalReaderPolarityNormal);
    signal_reader_set_trigger(instance->signal_reader, SignalReaderTriggerRisingFallingEdge);

    return instance;
}

void iso15693_parser_free(Iso15693Parser* instance) {
    furi_assert(instance);

    bit_buffer_free(instance->parsed_frame);
    signal_reader_free(instance->signal_reader);
    free(instance);
}

void iso15693_parser_reset(Iso15693Parser* instance) {
    furi_assert(instance);

    instance->state = Iso15693ParserStateParseSoF;
    if(instance->detect_mode) instance->mode = Iso15693ParserMode1OutOf4;

    instance->next_byte = 0;
    instance->next_byte_part = 0;
    instance->pulse_found = false;
    instance->eof_received = false;

    bit_buffer_reset(instance->parsed_frame);
}

static bool iso15693_parser_append_next_byte(Iso15693Parser* instance) {
    // Overlong frame (noise): drop it instead of overflowing parsed_frame
    if(bit_buffer_get_size_bytes(instance->parsed_frame) >=
       bit_buffer_get_capacity_bytes(instance->parsed_frame))
        return false;
    bit_buffer_append_byte(instance->parsed_frame, instance->next_byte);

    instance->next_byte = 0;
    instance->next_byte_part = 0;
    instance->pulse_found = false;

    return true;
}

// 8 slots: 2 bits in 1 out of 4 mode, else 4 of the 256 pulse positions. False: broken frame
static bool iso15693_parser_parse_slots(Iso15693Parser* instance, uint8_t slots) {
    const uint8_t pulse_patterns[] = {0x02, 0x08, 0x20, 0x80};

    size_t pulse = 0;
    while(pulse < COUNT_OF(pulse_patterns) && slots != pulse_patterns[pulse])
        pulse++;
    const bool pulse_valid = pulse < COUNT_OF(pulse_patterns);

    if(instance->mode == Iso15693ParserMode1OutOf4) {
        if(!pulse_valid) return false;
        instance->next_byte |= pulse << (instance->next_byte_part * 2);
        instance->next_byte_part++;
        return instance->next_byte_part < 4 || iso15693_parser_append_next_byte(instance);
    }

    if(pulse_valid) {
        if(instance->pulse_found) return false;
        instance->pulse_found = true;
        instance->next_byte = instance->next_byte_part * 4 + pulse;
    } else if(slots != 0x00) {
        return false;
    }
    instance->next_byte_part++;
    if(instance->next_byte_part < 64) return true;

    // A byte without a pulse: noise looked like a SOF, or the reader is gone
    return instance->pulse_found && iso15693_parser_append_next_byte(instance);
}

// Decodes in the DMA interrupt: the sampling does not wait for a late worker
static void signal_reader_callback(SignalReaderEvent event, void* context) {
    furi_assert(context);
    furi_assert(event.data->data);
    furi_assert(event.data->len == ISO15693_PARSER_SIGNAL_READER_BUFF_SIZE / 2);

    const uint32_t now = DWT->CYCCNT;
    Iso15693Parser* instance = context;
    furi_assert(instance->callback);

    // The result is final, but the sampling goes on until the worker stops it
    if(instance->eof_received || instance->state == Iso15693ParserStateFail) return;

    const uint8_t sof_1_out_of_4 = 0x21;
    const uint8_t sof_1_out_of_256 = 0x81;
    const uint8_t eof_single = 0x01;
    const uint8_t eof = 0x04;
    const uint8_t slots = event.data->data[0];

    if(instance->state == Iso15693ParserStateParseSoF) {
        instance->frame_start = now - ISO15693_PARSER_SOF_START_LAG;
        if(slots == sof_1_out_of_4) {
            if(instance->detect_mode) instance->mode = Iso15693ParserMode1OutOf4;
            instance->state = Iso15693ParserStateParseFrame;
        } else if(slots == sof_1_out_of_256) {
            if(instance->detect_mode) instance->mode = Iso15693ParserMode1OutOf256;
            instance->state = Iso15693ParserStateParseFrame;
        } else if(slots == eof_single) {
            instance->frame_start = now - ISO15693_PARSER_LONE_EOF_START_LAG;
            instance->frame_end = now - ISO15693_PARSER_LONE_EOF_END_LAG;
            instance->eof_received = true;
        } else {
            instance->state = Iso15693ParserStateFail;
        }
    } else if(slots == eof && instance->next_byte_part == 0) {
        instance->frame_end = now - ISO15693_PARSER_EOF_END_LAG;
        instance->eof_received = true;
    } else if(!iso15693_parser_parse_slots(instance, slots)) {
        instance->state = Iso15693ParserStateFail;
    }

    if(instance->eof_received || instance->state == Iso15693ParserStateFail) {
        instance->callback(Iso15693ParserEventDataReceived, instance->context);
    }
}

static void iso15693_parser_start_signal_reader(Iso15693Parser* instance) {
    iso15693_parser_reset(instance);
    signal_reader_start(instance->signal_reader, signal_reader_callback, instance);
}

void iso15693_parser_start(
    Iso15693Parser* instance,
    Iso15693ParserCallback callback,
    void* context) {
    furi_assert(instance);
    furi_assert(callback);

    instance->callback = callback;
    instance->context = context;
    iso15693_parser_start_signal_reader(instance);
}

void iso15693_parser_stop(Iso15693Parser* instance) {
    furi_assert(instance);

    signal_reader_stop(instance->signal_reader);
}

bool iso15693_parser_run(Iso15693Parser* instance) {
    if(instance->state == Iso15693ParserStateFail) {
        iso15693_parser_stop(instance);
        iso15693_parser_start_signal_reader(instance);
    }

    return instance->eof_received;
}

size_t iso15693_parser_get_data_size_bytes(Iso15693Parser* instance) {
    furi_assert(instance);

    return bit_buffer_get_size_bytes(instance->parsed_frame);
}

void iso15693_parser_get_data(
    Iso15693Parser* instance,
    uint8_t* buff,
    size_t buff_size,
    size_t* data_bits) {
    furi_assert(instance);
    furi_assert(buff);
    furi_assert(data_bits);

    bit_buffer_write_bytes(instance->parsed_frame, buff, buff_size);
    *data_bits = bit_buffer_get_size(instance->parsed_frame);
}

void iso15693_parser_get_frame_time(Iso15693Parser* instance, uint32_t* start, uint32_t* end) {
    furi_assert(instance);
    furi_assert(start);
    furi_assert(end);

    *start = instance->frame_start;
    *end = instance->frame_end;
}

void iso15693_parser_detect_mode(Iso15693Parser* instance) {
    furi_assert(instance);

    instance->detect_mode = true;
}

void iso15693_parser_force_1outof4(Iso15693Parser* instance) {
    furi_assert(instance);

    instance->detect_mode = false;
    instance->mode = Iso15693ParserMode1OutOf4;
}

void iso15693_parser_force_1outof256(Iso15693Parser* instance) {
    furi_assert(instance);

    instance->detect_mode = false;
    instance->mode = Iso15693ParserMode1OutOf256;
}
