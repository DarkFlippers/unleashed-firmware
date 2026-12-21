#include "blank.h"

#include <furi.h>
#include <bit_lib/bit_lib.h>
#include <string.h>

#define TAG "ArcticBear"

// DD, A6 and 4D are undocumented: from logic analyzer captures of a TMD-5S writing the blank
#define ARCTIC_BEAR_CMD_SKIP_ROM  0xCC
#define ARCTIC_BEAR_CMD_IDENTIFY  0xDD
#define ARCTIC_BEAR_CMD_WRITE_ROM 0xA6
#define ARCTIC_BEAR_CMD_COMMIT    0x4D
#define ARCTIC_BEAR_CMD_READ_ROM  0x33

#define ARCTIC_BEAR_COMMIT_MS 40 // the TMD-5S wait; nothing shorter was tried

static const uint8_t arctic_bear_id[] = {'I', 'k', 'e', 'y', '\0'};

static bool arctic_bear_identify(OneWireHost* host) {
    uint8_t id[sizeof(arctic_bear_id)];

    onewire_host_set_timings_default(host);

    FURI_CRITICAL_ENTER();
    const bool present = onewire_host_reset(host);
    if(present) {
        onewire_host_write(host, ARCTIC_BEAR_CMD_SKIP_ROM);
        onewire_host_write(host, ARCTIC_BEAR_CMD_IDENTIFY);
        onewire_host_read_bytes(host, id, sizeof(id));
    }
    FURI_CRITICAL_EXIT();

    return present && memcmp(id, arctic_bear_id, sizeof(id)) == 0;
}

static bool arctic_bear_write_rom(OneWireHost* host, const uint8_t* data, size_t data_size) {
    bool taken = false;

    FURI_CRITICAL_ENTER();
    const bool present = onewire_host_reset(host);
    if(present) {
        onewire_host_write(host, ARCTIC_BEAR_CMD_WRITE_ROM);
        onewire_host_write_bytes(host, data, data_size);
        taken = onewire_host_reset(host);
    }
    if(taken) {
        onewire_host_write(host, ARCTIC_BEAR_CMD_SKIP_ROM);
        onewire_host_write(host, ARCTIC_BEAR_CMD_COMMIT);
    }
    FURI_CRITICAL_EXIT();

    // Lifted after identify, or went silent on the write command
    if(!present) {
        FURI_LOG_W(TAG, "No presence before A6");
    } else if(!taken) {
        FURI_LOG_W(TAG, "No presence after A6 + ROM");
    }

    return taken;
}

static bool arctic_bear_read_rom(OneWireHost* host, uint8_t* rom, size_t size) {
    FURI_CRITICAL_ENTER();
    const bool present = onewire_host_reset(host);
    if(present) {
        onewire_host_write(host, ARCTIC_BEAR_CMD_READ_ROM);
        onewire_host_read_bytes(host, rom, size);
    }
    FURI_CRITICAL_EXIT();

    return present;
}

static bool arctic_bear_write_dallas(
    OneWireHost* host,
    const uint8_t* data,
    const iButtonWriteTargetContext* write_ctx) {
    UNUSED(write_ctx);

    onewire_host_set_timings_default(host);

    if(!arctic_bear_write_rom(host, data, IBUTTON_BLANK_ROM_SIZE)) return false;

    // Unmasked: the blank needs no bus activity while it commits
    furi_delay_ms(ARCTIC_BEAR_COMMIT_MS);

    uint8_t rom[IBUTTON_BLANK_ROM_SIZE];
    if(!arctic_bear_read_rom(host, rom, sizeof(rom))) {
        FURI_LOG_W(TAG, "No presence after the commit");
        return false;
    }

    if(memcmp(rom, data, sizeof(rom)) != 0) {
        FURI_LOG_W(
            TAG,
            "Read back %016llX, wrote %016llX",
            bit_lib_bytes_to_num_be(rom, sizeof(rom)),
            bit_lib_bytes_to_num_be(data, sizeof(rom)));
        return false;
    }

    return true;
}

const iButtonBlank ibutton_blank_arctic_bear = {
    .name = "Arctic Bear",
    // Other blanks only get its identify query, which writes nothing
    .enabled_by_default = true,
    .identify = arctic_bear_identify,
    .write = {[iButtonBlankKeyTypeDallas] = arctic_bear_write_dallas},
};
