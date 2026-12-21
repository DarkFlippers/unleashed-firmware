#include "dallas_common.h"

#include <core/common_defines.h>
#include <one_wire/maxim_crc.h>

#define BITS_IN_BYTE 8U

#define DALLAS_COMMON_ROM_DATA_KEY_V1 "Data"
#define DALLAS_COMMON_ROM_DATA_KEY_V2 "Rom Data"

#define DALLAS_COMMON_COPY_SCRATCH_MIN_TIMEOUT_US 5U
#define DALLAS_COMMON_COPY_SCRATCH_POLL_COUNT     20U

#define DALLAS_COMMON_READ_MEM_CHUNK_SIZE 8U

#define DALLAS_COMMON_END_ADDRESS_MASK 0x01F
#define DALLAS_COMMON_STATUS_FLAG_PF   (1U << 5)
#define DALLAS_COMMON_STATUS_FLAG_OF   (1U << 6)
#define DALLAS_COMMON_STATUS_FLAG_AA   (1U << 7)

#define DALLAS_COMMON_BRIEF_HEAD_COUNT 4U
#define DALLAS_COMMON_BRIEF_TAIL_COUNT 3U

#define BITS_IN_BYTE 8U
#define BITS_IN_KBIT 1024U
#define BITS_IN_MBIT (BITS_IN_KBIT * 1024U)

bool dallas_common_skip_rom(OneWireHost* host) {
    onewire_host_write(host, DALLAS_COMMON_CMD_SKIP_ROM);
    return true;
}

bool dallas_common_read_rom(OneWireHost* host, DallasCommonRomData* rom_data) {
    onewire_host_write(host, DALLAS_COMMON_CMD_READ_ROM);
    onewire_host_read_bytes(host, rom_data->bytes, sizeof(DallasCommonRomData));

    return dallas_common_is_valid_crc(rom_data);
}

bool dallas_common_reset_and_read_rom(OneWireHost* host, DallasCommonRomData* rom_data) {
    FURI_CRITICAL_ENTER();
    const bool present = onewire_host_reset(host);
    if(present) dallas_common_read_rom(host, rom_data);
    FURI_CRITICAL_EXIT();

    // No device has family code 0: the line was shorted. All zeroes would pass the CRC.
    return present && rom_data->fields.family_code != 0;
}

bool dallas_common_write_scratchpad(
    OneWireHost* host,
    uint16_t address,
    const uint8_t* data,
    size_t data_size) {
    onewire_host_write(host, DALLAS_COMMON_CMD_WRITE_SCRATCH);
    onewire_host_write(host, (uint8_t)address);
    onewire_host_write(host, (uint8_t)(address >> BITS_IN_BYTE));

    onewire_host_write_bytes(host, data, data_size);

    return true;
}

bool dallas_common_read_scratchpad(
    OneWireHost* host,
    DallasCommonAddressRegs* regs,
    uint8_t* data,
    size_t data_size) {
    onewire_host_write(host, DALLAS_COMMON_CMD_READ_SCRATCH);
    onewire_host_read_bytes(host, regs->bytes, sizeof(DallasCommonAddressRegs));
    onewire_host_read_bytes(host, data, data_size);

    return true;
}

bool dallas_common_copy_scratchpad(
    OneWireHost* host,
    const DallasCommonAddressRegs* regs,
    uint32_t timeout_us) {
    onewire_host_write(host, DALLAS_COMMON_CMD_COPY_SCRATCH);
    onewire_host_write_bytes(host, regs->bytes, sizeof(DallasCommonAddressRegs));

    const uint32_t poll_delay =
        MAX(timeout_us / DALLAS_COMMON_COPY_SCRATCH_POLL_COUNT,
            DALLAS_COMMON_COPY_SCRATCH_MIN_TIMEOUT_US);

    uint32_t time_elapsed;
    for(time_elapsed = 0; time_elapsed < timeout_us; time_elapsed += poll_delay) {
        if(!onewire_host_read_bit(host)) break;
        furi_delay_us(poll_delay);
    }

    return time_elapsed < timeout_us;
}

bool dallas_common_read_mem(OneWireHost* host, uint16_t address, uint8_t* data, size_t data_size) {
    FURI_CRITICAL_ENTER();
    onewire_host_write(host, DALLAS_COMMON_CMD_READ_MEM);

    onewire_host_write(host, (uint8_t)address);
    onewire_host_write(host, (uint8_t)(address >> BITS_IN_BYTE));
    FURI_CRITICAL_EXIT();

    // The device waits for the next read slot as long as it takes, so the scheduler runs in between
    for(size_t i = 0; i < data_size; i += DALLAS_COMMON_READ_MEM_CHUNK_SIZE) {
        const size_t chunk_size = MIN(data_size - i, DALLAS_COMMON_READ_MEM_CHUNK_SIZE);

        FURI_CRITICAL_ENTER();
        onewire_host_read_bytes(host, data + i, (uint16_t)chunk_size);
        FURI_CRITICAL_EXIT();
    }

    return true;
}

// A write goes page by page, each step a transaction of its own: the scheduler runs in between
static bool dallas_common_select_page_device(OneWireHost* host) {
    return onewire_host_reset(host) && dallas_common_skip_rom(host);
}

static bool dallas_common_read_page_scratchpad(
    OneWireHost* host,
    DallasCommonAddressRegs* regs,
    uint8_t* scratch,
    size_t size) {
    FURI_CRITICAL_ENTER();
    const bool success = dallas_common_select_page_device(host) &&
                         dallas_common_read_scratchpad(host, regs, scratch, size);
    FURI_CRITICAL_EXIT();

    return success;
}

static bool dallas_common_write_page_scratchpad(
    OneWireHost* host,
    uint16_t address,
    const uint8_t* data,
    size_t size) {
    FURI_CRITICAL_ENTER();
    const bool success = dallas_common_select_page_device(host) &&
                         dallas_common_write_scratchpad(host, address, data, size);
    FURI_CRITICAL_EXIT();

    return success;
}

static bool dallas_common_copy_page_scratchpad(
    OneWireHost* host,
    const DallasCommonAddressRegs* regs,
    uint32_t timeout_us) {
    FURI_CRITICAL_ENTER();
    const bool success = dallas_common_select_page_device(host) &&
                         dallas_common_copy_scratchpad(host, regs, timeout_us);
    FURI_CRITICAL_EXIT();

    return success;
}

static bool dallas_common_write_page(
    OneWireHost* host,
    uint32_t timeout_us,
    uint16_t address,
    const uint8_t* data,
    uint8_t* scratch,
    size_t page_size) {
    DallasCommonAddressRegs regs;

    // Verify the scratchpad before it is written to internal memory
    if(!dallas_common_write_page_scratchpad(host, address, data, page_size)) return false;
    if(!dallas_common_read_page_scratchpad(host, &regs, scratch, page_size)) return false;
    if(memcmp(data, scratch, page_size) != 0) return false;

    if(!dallas_common_copy_page_scratchpad(host, &regs, timeout_us)) return false;

    // The AA flag tells that the copy was made
    if(!dallas_common_read_page_scratchpad(host, &regs, scratch, 0)) return false;
    return regs.fields.status & DALLAS_COMMON_STATUS_FLAG_AA;
}

bool dallas_common_write_mem(
    OneWireHost* host,
    uint32_t timeout_us,
    size_t page_size,
    const uint8_t* data,
    size_t data_size) {
    // Data size must be a multiple of page size
    furi_check(data_size % page_size == 0);

    uint8_t* scratch = malloc(page_size);
    bool success = true;

    for(size_t i = 0; i < data_size && success; i += page_size) {
        success = dallas_common_write_page(host, timeout_us, i, data + i, scratch, page_size);
    }

    free(scratch);

    return success;
}

bool dallas_common_emulate_search_rom(OneWireSlave* bus, const DallasCommonRomData* rom_data) {
    for(size_t i = 0; i < sizeof(DallasCommonRomData); i++) {
        for(size_t j = 0; j < BITS_IN_BYTE; j++) {
            bool bit = (rom_data->bytes[i] >> j) & 0x01;

            if(!onewire_slave_send_bit(bus, bit)) return false;
            if(!onewire_slave_send_bit(bus, !bit)) return false;

            onewire_slave_receive_bit(bus);
            // TODO FL-3530: check for errors and return if any
        }
    }

    return true;
}

bool dallas_common_emulate_read_rom(OneWireSlave* bus, const DallasCommonRomData* rom_data) {
    return onewire_slave_send(bus, rom_data->bytes, sizeof(DallasCommonRomData));
}

bool dallas_common_emulate_read_mem(OneWireSlave* bus, const uint8_t* data, size_t data_size) {
    bool success = false;

    union {
        uint8_t bytes[sizeof(uint16_t)];
        uint16_t word;
    } address;

    do {
        if(!onewire_slave_receive(bus, address.bytes, sizeof(address))) break;
        if(address.word >= data_size) break;
        if(!onewire_slave_send(bus, data + address.word, data_size - address.word)) break;

        success = true;
    } while(false);

    return success;
}

bool dallas_common_save_rom_data(FlipperFormat* ff, const DallasCommonRomData* rom_data) {
    return flipper_format_write_hex(
        ff, DALLAS_COMMON_ROM_DATA_KEY_V2, rom_data->bytes, sizeof(DallasCommonRomData));
}

bool dallas_common_load_rom_data(
    FlipperFormat* ff,
    uint32_t format_version,
    DallasCommonRomData* rom_data) {
    switch(format_version) {
    case 1:
        return flipper_format_read_hex(
            ff, DALLAS_COMMON_ROM_DATA_KEY_V1, rom_data->bytes, sizeof(DallasCommonRomData));
    case 2:
        return flipper_format_read_hex(
            ff, DALLAS_COMMON_ROM_DATA_KEY_V2, rom_data->bytes, sizeof(DallasCommonRomData));
    default:
        return false;
    }
}

bool dallas_common_is_valid_crc(const DallasCommonRomData* rom_data) {
    const uint8_t crc_calculated =
        maxim_crc8(rom_data->bytes, sizeof(DallasCommonRomData) - 1, MAXIM_CRC8_INIT);
    const uint8_t crc_received = rom_data->fields.checksum;

    return crc_calculated == crc_received;
}

void dallas_common_render_uid(FuriString* result, const DallasCommonRomData* rom_data) {
    furi_string_cat_printf(result, "ID: ");
    for(size_t i = 0; i < sizeof(DallasCommonRomData); ++i) {
        furi_string_cat_printf(result, "%02X ", rom_data->bytes[i]);
    }
}

void dallas_common_render_brief_data(
    FuriString* result,
    const DallasCommonRomData* rom_data,
    const uint8_t* mem_data,
    size_t mem_size,
    const char* mem_name) {
    UNUSED(mem_data);

    furi_string_cat_printf(result, "ID: ");
    for(size_t i = 0; i < sizeof(rom_data->bytes); ++i) {
        furi_string_cat_printf(result, "%02X ", rom_data->bytes[i]);
    }
    furi_string_cat_printf(result, "\nFamily Code: %02X\n", rom_data->bytes[0]);

    const char* size_prefix = "";
    size_t mem_size_bits = mem_size * BITS_IN_BYTE;

    if(mem_size_bits >= BITS_IN_MBIT) {
        size_prefix = "M";
        mem_size_bits /= BITS_IN_MBIT;
    } else if(mem_size_bits >= BITS_IN_KBIT) {
        size_prefix = "K";
        mem_size_bits /= BITS_IN_KBIT;
    }

    furi_string_cat_printf(result, "%s: %zu %sbit\n", mem_name, mem_size_bits, size_prefix);
}

void dallas_common_render_crc_error(FuriString* result, const DallasCommonRomData* rom_data) {
    furi_string_set(result, "\e#CRC Error\e#\n");

    const size_t data_size = sizeof(DallasCommonRomData);

    for(size_t i = 0; i < data_size; ++i) {
        furi_string_cat_printf(
            result, (i < data_size - 1) ? "%02X " : "\e!%02X\e!", rom_data->bytes[i]);
    }

    furi_string_cat_printf(
        result,
        "\nExpected CRC: \e!%02X\e!",
        maxim_crc8(rom_data->bytes, sizeof(DallasCommonRomData) - 1, MAXIM_CRC8_INIT));
}

void dallas_common_apply_edits(DallasCommonRomData* rom_data, uint8_t family_code) {
    rom_data->fields.family_code = family_code;
    const uint8_t crc =
        maxim_crc8(rom_data->bytes, sizeof(DallasCommonRomData) - 1, MAXIM_CRC8_INIT);
    rom_data->fields.checksum = crc;
}
