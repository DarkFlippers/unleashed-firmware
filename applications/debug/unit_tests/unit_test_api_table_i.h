#include <update_util/resources/manifest.h>
#include <nfc/protocols/slix/slix_i.h>
#include <nfc/protocols/iso15693_3/iso15693_3_poller_i.h>
#include <nfc/protocols/mf_plus/mf_plus_crypto.h>
#include <nfc/protocols/texkom/texkom_i.h>
#include <nfc/protocols/mf_classic/mf_classic_nonce_i.h>
#include <FreeRTOS.h>
#include <FreeRTOS-Kernel/include/queue.h>
#include <task.h>

#include <ibutton/ibutton_key_i.h>
#include <ibutton/ibutton_protocols.h>
#include <ibutton/ibutton_write_targets_i.h>
#include <ibutton/protocols/blanks/rw057cm.h>
#include <ibutton/protocols/blanks/rw1990.h>
#include <ibutton/protocols/blanks/tm01x.h>
#include <ibutton/protocols/misc/protocol_group_misc_defs.h>
#include <lfrfid/tools/hitags.h>
#include <subghz/blocks/generic_i.h>
#include <subghz/subghz_ignore_list_i.h>
#include <rpc/rpc_i.h>
#include <flipper.pb.h>
#include <toolbox/cli/shell/cli_shell_line.h>

static constexpr auto unit_tests_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(resource_manifest_reader_alloc, ResourceManifestReader*, (Storage*)),
    API_METHOD(resource_manifest_reader_free, void, (ResourceManifestReader*)),
    API_METHOD(resource_manifest_reader_open, bool, (ResourceManifestReader*, const char*)),
    API_METHOD(resource_manifest_reader_next, ResourceManifestEntry*, (ResourceManifestReader*)),
    API_METHOD(resource_manifest_reader_previous, ResourceManifestEntry*, (ResourceManifestReader*)),
    API_METHOD(slix_process_iso15693_3_error, SlixError, (Iso15693_3Error)),
    API_METHOD(iso15693_3_poller_get_data, const Iso15693_3Data*, (Iso15693_3Poller*)),
    API_METHOD(mf_plus_crypto_cmac, void, (const uint8_t*, const uint8_t*, size_t, uint8_t*)),
    API_METHOD(mf_plus_crypto_cmac8, void, (const uint8_t*, const uint8_t*, size_t, uint8_t*)),
    API_METHOD(mf_classic_nonce_static_enc_seed, uint16_t, (uint32_t, uint8_t)),
    API_METHOD(mf_classic_nonce_static_enc, uint32_t, (uint16_t, uint64_t)),
    API_METHOD(mf_plus_crypto_build_read_iv, void, (const uint8_t*, uint16_t, uint16_t, uint8_t*)),
    API_METHOD(mf_plus_crypto_build_write_iv, void, (const uint8_t*, uint16_t, uint16_t, uint8_t*)),
    API_METHOD(texkom_decode_intervals, bool, (TexkomData*, const uint8_t*, size_t)),
    API_METHOD(texkom_update_crc, void, (TexkomData*)),
    API_METHOD(texkom_make_blank, bool, (TexkomData*, TexkomType)),
    API_METHOD(hitags_selftest, const char*, ()),
    API_METHOD(ibutton_key_get_protocol_data, iButtonProtocolData*, (const iButtonKey*)),
    API_METHOD(ibutton_key_get_protocol_data_size, size_t, (const iButtonKey*)),
    API_METHOD(ibutton_write_targets_default, iButtonWriteTargetMask, ()),
    API_METHOD(ibutton_write_target_by_order, iButtonWriteTarget, (size_t)),
    API_METHOD(ibutton_write_targets_for_key_type, iButtonWriteTargetMask, (iButtonBlankKeyType)),
    API_METHOD(
        ibutton_protocols_write_id_targets,
        bool,
        (iButtonProtocols*, iButtonKey*, const iButtonWriteTargetContext*)),
    API_METHOD(tm01x_make_image, void, (uint8_t*, iButtonBlankKeyType, const uint8_t*)),
    API_METHOD(rw057cm_make_rom, void, (uint8_t*, iButtonBlankKeyType, const uint8_t*)),
    API_METHOD(
        rw1990_write_v1,
        iButtonBlankWriteResult,
        (OneWireHost*, iButtonBlankKeyType, const uint8_t*, const iButtonWriteTargetContext*)),
    API_VARIABLE(ibutton_protocols_misc_dict, const ProtocolBase* const*),
    API_METHOD(subghz_ignore_list_alloc_from, SubGhzIgnoreList*, (const char*)),
    API_METHOD(subghz_block_generic_update_hex_u64, bool, (FlipperFormat*, const char*, uint64_t)),
    API_METHOD(
        subghz_block_generic_insert_or_update_hex_u64,
        bool,
        (FlipperFormat*, const char*, uint64_t)),
    API_METHOD(subghz_block_generic_read_hex_u64, bool, (FlipperFormat*, const char*, uint64_t*)),
    API_METHOD(rpc_system_storage_get_error, PB_CommandStatus, (FS_Error)),
    API_METHOD(xQueueSemaphoreTake, BaseType_t, (QueueHandle_t, TickType_t)),
    API_METHOD(
        xTaskGenericNotify,
        BaseType_t,
        (TaskHandle_t, UBaseType_t, uint32_t, eNotifyAction, uint32_t*)),
    API_METHOD(xTaskGetCurrentTaskHandle, TaskHandle_t, ()),
    API_METHOD(vQueueDelete, void, (QueueHandle_t)),
    API_METHOD(
        xQueueGenericCreateStatic,
        QueueHandle_t,
        (const UBaseType_t, const UBaseType_t, uint8_t*, StaticQueue_t*, const uint8_t)),
    API_METHOD(
        xQueueGenericSend,
        BaseType_t,
        (QueueHandle_t, const void* const, TickType_t, const BaseType_t)),
    API_METHOD(cli_shell_line_alloc, CliShellLine*, (CliShell*)),
    API_METHOD(cli_shell_line_free, void, (CliShellLine*)),
    API_METHOD(cli_shell_line_get_editing, FuriString*, (CliShellLine*)),
    API_METHOD(cli_shell_line_get_line_position, size_t, (CliShellLine*)),
    API_VARIABLE(cli_shell_line_key_combo_set, CliShellKeyComboSet),
    API_VARIABLE(PB_Main_msg, PB_Main_msg_t)));
