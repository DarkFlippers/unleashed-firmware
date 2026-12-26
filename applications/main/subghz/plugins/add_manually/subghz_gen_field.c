#include "subghz_add_manually_i.h"

#include <bit_lib/bit_lib.h>
#include <machine/endian.h>
#include <lib/subghz/protocols/ppa.h>
#include <lib/subghz/protocols/prastel.h>

typedef struct {
    uint8_t offset;
    uint8_t size;
    uint64_t max;
} SubGhzGenFieldInfo;

#define GEN_FIELD(member, max_value) \
    {offsetof(GenInfo, member), sizeof(((GenInfo*)0)->member), max_value}

/* What a protocol asks for, and the largest value its frame has room for. The encoders cut a larger
 * one or let it spill into the next field: a long KeeLoq serial changes the button.
 * For a serial it is a mask too: a digit that is 0 at its end has to be 0 in the serial. */
static const SubGhzGenFieldInfo subghz_gen_fields[][SubGhzGenFieldNum] = {
    [GenFaacSLH] =
        {GEN_FIELD(faac_slh.serial, 0xFFFFFFF),
         GEN_FIELD(faac_slh.btn, 0xF),
         GEN_FIELD(faac_slh.cnt, 0xFFFFF)},
    [GenKeeloq] =
        {GEN_FIELD(keeloq.serial, 0xFFFFFFF),
         GEN_FIELD(keeloq.btn, 0xF),
         GEN_FIELD(keeloq.cnt, UINT16_MAX)},
    [GenCameAtomo] =
        {[SubGhzGenFieldSerial] = GEN_FIELD(came_atomo.serial, UINT32_MAX),
         [SubGhzGenFieldCounter] = GEN_FIELD(came_atomo.cnt, UINT16_MAX)},
    [GenKeeloqSeed] =
        {GEN_FIELD(keeloq_seed.serial, 0xFFFFFFF),
         GEN_FIELD(keeloq_seed.btn, 0xF),
         GEN_FIELD(keeloq_seed.cnt, UINT16_MAX)},
    [GenAlutechAt4n] =
        {GEN_FIELD(alutech_at_4n.serial, UINT32_MAX),
         GEN_FIELD(alutech_at_4n.btn, UINT8_MAX),
         GEN_FIELD(alutech_at_4n.cnt, UINT16_MAX)},
    [GenSomfyTelis] =
        {GEN_FIELD(somfy_telis.serial, 0xFFFFFF),
         GEN_FIELD(somfy_telis.btn, 0xF),
         GEN_FIELD(somfy_telis.cnt, UINT16_MAX)},
    [GenSomfyKeytis] =
        {GEN_FIELD(somfy_keytis.serial, 0xFFFFFF),
         GEN_FIELD(somfy_keytis.btn, 0xF),
         GEN_FIELD(somfy_keytis.cnt, UINT16_MAX)},
    [GenKingGatesStylo4k] =
        {GEN_FIELD(kinggates_stylo_4k.serial, UINT32_MAX),
         GEN_FIELD(kinggates_stylo_4k.btn, 0xF),
         GEN_FIELD(kinggates_stylo_4k.cnt, UINT16_MAX)},
    [GenBenincaARC] =
        {GEN_FIELD(beninca_arc.serial, UINT32_MAX),
         GEN_FIELD(beninca_arc.btn, UINT8_MAX),
         GEN_FIELD(beninca_arc.cnt, UINT32_MAX)},
    [GenJarolift] =
        {GEN_FIELD(jarolift.serial, 0xFFFFF00),
         GEN_FIELD(jarolift.btn, 0xF),
         GEN_FIELD(jarolift.cnt, UINT16_MAX)},
    [GenDitecGOL4] =
        {GEN_FIELD(ditec_gol4.serial, UINT32_MAX),
         GEN_FIELD(ditec_gol4.btn, 0xF),
         GEN_FIELD(ditec_gol4.cnt, UINT16_MAX)},
    [GenNiceFlorS] =
        {GEN_FIELD(nice_flor_s.serial, 0xFFFFFFF),
         GEN_FIELD(nice_flor_s.btn, 0xF),
         GEN_FIELD(nice_flor_s.cnt, UINT16_MAX)},
    [GenSecPlus2] =
        {GEN_FIELD(sec_plus_2.serial, UINT32_MAX),
         GEN_FIELD(sec_plus_2.btn, UINT8_MAX),
         GEN_FIELD(sec_plus_2.cnt, 0xFFFFFFF)},
    [GenPhoenixV2] =
        {[SubGhzGenFieldSerial] = GEN_FIELD(phoenix_v2.serial, 0xFFFFFFF0),
         [SubGhzGenFieldCounter] = GEN_FIELD(phoenix_v2.cnt, UINT16_MAX)},
    [GenPrastel] =
        {GEN_FIELD(prastel.serial, SUBGHZ_PROTOCOL_PRASTEL_SERIAL_MASK),
         GEN_FIELD(prastel.btn, 4),
         GEN_FIELD(prastel.cnt, UINT16_MAX)},
    [GenBelKorn] =
        {GEN_FIELD(belkorn.serial, 0xFFFFFFFFF),
         GEN_FIELD(belkorn.btn, 0x3F),
         GEN_FIELD(belkorn.cnt, UINT16_MAX)},
    [GenPPA] =
        {GEN_FIELD(ppa.serial, SUBGHZ_PROTOCOL_PPA_SERIAL_MASK),
         GEN_FIELD(ppa.btn, 3),
         GEN_FIELD(ppa.cnt, 0xFFF)},
    [GenNeroRadio] = {GEN_FIELD(nero_radio.serial, 0xFFFFFF), GEN_FIELD(nero_radio.btn, UINT8_MAX)},
    [GenAERF] =
        {GEN_FIELD(aerf.serial, 0xFFFFFFF),
         GEN_FIELD(aerf.btn, 0xF),
         GEN_FIELD(aerf.cnt, UINT16_MAX)},
    [GenHoneywell] = {GEN_FIELD(honeywell.serial, 0xFFFFF)}, // Button comes from a menu
};

static const char* const subghz_gen_field_names[SubGhzGenFieldNum] = {
    [SubGhzGenFieldSerial] = "SERIAL",
    [SubGhzGenFieldButton] = "BUTTON",
    [SubGhzGenFieldCounter] = "COUNTER",
};

static const SubGhzGenFieldInfo* subghz_gen_field_info(SubGhz* subghz, SubGhzGenField field) {
    furi_check(subghz->gen_info->type < COUNT_OF(subghz_gen_fields));
    const SubGhzGenFieldInfo* info = &subghz_gen_fields[subghz->gen_info->type][field];
    furi_check(info->size);
    return info;
}

static uint8_t* subghz_gen_field_bytes(SubGhz* subghz, SubGhzGenField field) {
    return (uint8_t*)subghz->gen_info + subghz_gen_field_info(subghz, field)->offset;
}

static void subghz_gen_field_byte_input_callback(void* context) {
    SubGhz* subghz = context;

    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventByteInputDone);
}

static void subghz_gen_field_edit(SubGhz* subghz, SubGhzGenField field, FuriString* header) {
    byte_input_set_header_text(subghz->byte_input, furi_string_get_cstr(header));
    byte_input_set_result_callback(
        subghz->byte_input,
        subghz_gen_field_byte_input_callback,
        NULL,
        subghz,
        subghz_gen_field_bytes(subghz, field),
        subghz_gen_field_info(subghz, field)->size);
}

void subghz_gen_field_swap(SubGhz* subghz, SubGhzGenField field) {
    uint8_t* bytes = subghz_gen_field_bytes(subghz, field);
    const uint8_t size = subghz_gen_field_info(subghz, field)->size;

    // The 5 bytes of BelKorn are big endian already
    if(size == sizeof(uint16_t)) {
        *((uint16_t*)bytes) = __bswap16(*((uint16_t*)bytes));
    } else if(size == sizeof(uint32_t)) {
        *((uint32_t*)bytes) = __bswap32(*((uint32_t*)bytes));
    }
}

void subghz_gen_field_enter(SubGhz* subghz, SubGhzGenField field) {
    subghz_gen_field_swap(subghz, field);

    FuriString* header =
        furi_string_alloc_printf("Enter %s in hex", subghz_gen_field_names[field]);
    subghz_gen_field_edit(subghz, field, header);
    furi_string_free(header);

    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdByteInput);
}

bool subghz_gen_field_save(SubGhz* subghz, SubGhzGenField field) {
    const SubGhzGenFieldInfo* info = subghz_gen_field_info(subghz, field);
    const uint64_t value =
        bit_lib_bytes_to_num_be(subghz_gen_field_bytes(subghz, field), info->size);

    FuriString* error = furi_string_alloc();
    if(value > info->max) {
        furi_string_printf(
            error, "Max %s: %0*llX", subghz_gen_field_names[field], info->size * 2, info->max);
    } else if(field == SubGhzGenFieldSerial && (value & ~info->max)) {
        furi_string_printf(error, "SERIAL must end with %0*d", __builtin_ctzll(info->max) / 4, 0);
    }

    const bool fits = furi_string_empty(error);
    if(fits) {
        subghz_gen_field_swap(subghz, field);
    } else {
        notification_message(subghz->notifications, &sequence_error);
        // Starts over at the first digit, and leaves the alternate input, which hides the header
        subghz_gen_field_edit(subghz, field, error);
    }
    furi_string_free(error);

    return fits;
}
