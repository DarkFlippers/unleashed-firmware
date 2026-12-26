#include <subghz/helpers/subghz_gen_info.h>
#include "subghz_txrx_create_protocol_key.h"
#include <lib/subghz/protocols/protocol_items.h>
#include <lib/subghz/blocks/math.h>

void subghz_gen_info_reset(GenInfo* gen_info) {
    furi_assert(gen_info);
    memset(gen_info, 0, sizeof(GenInfo));
}

void subghz_scene_set_type_fill_generation_infos(GenInfo* infos_dest, SetType type) {
    GenInfo gen_info = {0};
    uint64_t key = (uint64_t)rand();

    uint64_t gangqi_key;
    subghz_txrx_gen_serial_gangqi(&gangqi_key);

    uint64_t marantec_key;
    subghz_txrx_gen_key_marantec(&marantec_key);

    switch(type) {
    case SetTypePricenton:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_PRINCETON_NAME,
            .data.key = (key & 0x00FFFFF0) | 0x4, // btn 0x1, 0x2, 0x4, 0x8
            .data.bits = 24,
            .data.te = 400,
            .data.te_min = 109,
            .data.te_max = 689,
            .data.gt = 30,
            .data.gt_min = 15,
            .data.gt_max = 72};
        break;
    case SetTypeTelcomaEdge:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_TELCOMA_EDGE_NAME,
            // 0xFF preamble + serial; one-hot channel in low 3 bits
            // (gate = 0, others 0x1 / 0x2 / 0x4)
            .data.key = 0xFF000000 | (key & 0x00FFFFF8),
            .data.bits = 32};
        break;
    case SetTypeZKTeco:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 430500000,
            .data.name = SUBGHZ_PROTOCOL_PRINCETON_NAME,
            .data.key = (key & 0x00FFFF00) | 0x30, // btn 0x30(UP), 0x03(STOP), 0x0C(DOWN)
            .data.bits = 24,
            .data.te = 357,
            .data.te_min = 109,
            .data.te_max = 689,
            .data.gt = 30,
            .data.gt_min = 15,
            .data.gt_max = 72};
        break;
    case SetTypeNiceFlo12bit:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_NICE_FLO_NAME,
            .data.key = (key & 0x00000FF0) | 0x1, // btn 0x1, 0x2, 0x4
            .data.bits = 12,
            .data.te = 0};
        break;
    case SetTypeNiceFlo24bit:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_NICE_FLO_NAME,
            .data.key = (key & 0x00FFFFF0) | 0x4, // btn 0x1, 0x2, 0x4, 0x8
            .data.bits = 24,
            .data.te = 0};
        break;
    case SetTypeFaacTm:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_FAAC_TM_NAME,
            .data.key = (key & 0xFFF), // 12 dip switches, no button field
            .data.bits = 12,
            .data.te = 400,
            .data.te_min = 101,
            .data.te_max = 999};
        break;
    case SetTypeCAME12bit:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_CAME_NAME,
            .data.key = (key & 0x00000FF0) | 0x1, // btn 0x1, 0x2, 0x4
            .data.bits = 12,
            .data.te = 0};
        break;
    case SetTypeCAME24bit:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_CAME_NAME,
            .data.key = (key & 0x00FFFFF0) | 0x4, // btn 0x1, 0x2, 0x4, 0x8
            .data.bits = 24,
            .data.te = 0};
        break;
    case SetTypeRoger:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_ROGER_NAME,
            .data.key = (key & 0xFFFF000) | 0x0000101, // button code 0x1 and (crc?) is 0x01
            .data.bits = 28,
            .data.te = 0};
        break;
    case SetTypeLinear:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 300000000,
            .data.name = SUBGHZ_PROTOCOL_LINEAR_NAME,
            .data.key = (key & 0x3FF),
            .data.bits = 10,
            .data.te = 0};
        break;
    case SetTypeBETT:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_BETT_NAME,
            .data.key = (key & 0x0000FFF0),
            .data.bits = 18,
            .data.te = 0};
        break;
    case SetTypeCAMETwee:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_CAME_TWEE_NAME,
            .data.key = 0x003FFF7200000000 | ((key & 0x0FFFFF00) ^ 0xE0E0E0EE),
            .data.bits = 54,
            .data.te = 0};
        break;
    case SetTypeCAMETwinFM:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "FM238",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_CAME_TWEE_NAME,
            .data.key = 0x003FFF7200000000 | ((key & 0x0FFFFF00) ^ 0xE0E0E0EE),
            .data.bits = 54,
            .data.te = 0};
        break;
    case SetTypeGateTX:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_GATE_TX_NAME, // btn 0xF, 0xC, 0xA, 0x6 (?)
            .data.key = subghz_protocol_blocks_reverse_key((key & 0x00F0FF00) | 0xF0040, 24),
            .data.bits = 24,
            .data.te = 0};
        break;
    case SetTypeGangQi:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_GANGQI_NAME, // Add button 0xD arm and crc sum to the end
            .data.key = gangqi_key,
            .data.bits = 34,
            .data.te = 0};
        break;
    case SetTypeHollarm:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_HOLLARM_NAME, // Add button 0x2 and crc sum to the end
            .data.key = (key & 0x000FFF0000) | 0xF0B0002200 |
                        ((((((key & 0x000FFF0000) | 0xF0B0002200) >> 32) & 0xFF) +
                          ((((key & 0x000FFF0000) | 0xF0B0002200) >> 24) & 0xFF) +
                          ((((key & 0x000FFF0000) | 0xF0B0002200) >> 16) & 0xFF) +
                          ((((key & 0x000FFF0000) | 0xF0B0002200) >> 8) & 0xFF)) &
                         0xFF),
            .data.bits = 42,
            .data.te = 0};
        break;
    case SetTypeNordIce:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            // Button 4 of 0x4, 0x8, 0x1, 0x2 at bits 12..9, plus bit 13 which is set on
            // every frame; bit 14 stays clear, the encoder sets it on one frame of the pair
            .data.name = SUBGHZ_PROTOCOL_NORD_ICE_NAME,
            .data.key = (key & 0x1FFFF81FF) | 0x2400,
            .data.bits = 33,
            .data.te = 0};
        break;
    case SetTypeReversRB2:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_REVERSRB2_NAME, // 64bits no buttons
            .data.key = (key & 0x00000FFFFFFFF000) | 0xFFFFF00000000000 | 0x0000000000000A00,
            .data.bits = 64,
            .data.te = 0};
        break;
    case SetTypeMarantec24:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 868350000,
            .data.name = SUBGHZ_PROTOCOL_MARANTEC24_NAME, // Add button code 0x8 to the end
            .data.key = (key & 0xFFFFF0) | 0x000008,
            .data.bits = 24,
            .data.te = 0};
        break;
    case SetTypeMarantec:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name =
                SUBGHZ_PROTOCOL_MARANTEC_NAME, // Button code is 0x4 and crc sum to the end
            .data.key = marantec_key,
            .data.bits = 49,
            .data.te = 0};
        break;
    case SetTypeFaacSLH:
        gen_info = (GenInfo){
            .type = GenFaacSLH,
            .mod = "AM650",
            .freq = 433920000,
            .faac_slh.serial = ((key & 0x00FFFFF0) | 0xA0000006) >> 4,
            .faac_slh.btn = 0x06,
            .faac_slh.cnt = 0x02,
            .faac_slh.seed = (uint32_t)key,
            .faac_slh.manuf = "FAAC_SLH"};
        break;
    case SetTypeGenius:
        // Genius shares the Faac SLH frame and differs only in the manufacture key
        gen_info = (GenInfo){
            .type = GenFaacSLH,
            .mod = "AM650",
            .freq = 433920000,
            .faac_slh.serial = ((key & 0x00FFFFF0) | 0xA0000006) >> 4,
            .faac_slh.btn = 0x06,
            .faac_slh.cnt = 0x02,
            .faac_slh.seed = (uint32_t)key,
            .faac_slh.manuf = "Genius"};
        break;
    case SetTypeBeninca:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x000FFF00) | 0x00800080,
            .keeloq.btn = 0x01,
            .keeloq.cnt = 0x05,
            .keeloq.manuf = "Beninca"};
        break;
    case SetTypeComunello:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x08,
            .keeloq.cnt = 0x05,
            .keeloq.manuf = "Comunello"};
        break;
    case SetTypeAllmatic:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x00FFFF00) | 0x01000011,
            .keeloq.btn = 0x0C,
            .keeloq.cnt = 0x05,
            .keeloq.manuf = "Beninca"};
        break;
    case SetTypeCenturion:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x0000FFFF),
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Centurion"};
        break;
    case SetTypeMonarch:
        // Seed carries the discriminator, which differs per remote - 0x100 and 0x280 are the
        // values seen so far. Advanced Add Manually asks for it, the quick path keeps 0x100
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = (key & 0x0000FFFF),
            .keeloq_seed.btn = 0x0A,
            .keeloq_seed.cnt = 0x03,
            .keeloq_seed.seed = 0x100,
            .keeloq_seed.manuf = "Monarch"};
        break;
    case SetTypePhantomHiland:
        // Seed carries the 12 bit discriminator: serial & 0x3FF in the low 10 bits, the top
        // 2 differing per remote. Advanced Add Manually asks for it, the quick path clears it
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = (key & 0x0FFFFFFF),
            .keeloq_seed.btn = 0x02,
            .keeloq_seed.cnt = 0x03,
            .keeloq_seed.seed = (key & 0x3FF),
            .keeloq_seed.manuf = "Phantom_Hiland"};
        break;
    case SetTypeKEY:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x0FFFFFFF),
            .keeloq.btn = 0x01,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "KEY"};
        break;
    case SetTypeJollyMotors:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x000FFFFF),
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Jolly_Motors"};
        break;
    case SetTypeElmesElectronic:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x00FFFFFF) | 0x02000000,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Elmes_Poland"};
        break;
    case SetTypeANMotorsAT4:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x000FFFFF) | 0x04700000,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x21,
            .keeloq.manuf = "AN-Motors"};
        break;
    case SetTypeAprimatic:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x000FFFFF) | 0x00600000,
            .keeloq.btn = 0x08,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Aprimatic"};
        break;
    case SetTypeGibidi:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Gibidi"};
        break;
    case SetTypeGSN:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x0FFFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "GSN"};
        break;
    case SetTypeHomeGate:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x0FFFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "HomeGate"};
        break;
    case SetTypeIronLogic:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFF0,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x05,
            .keeloq.manuf = "IronLogic"};
        break;
    case SetTypeIronLogicSmart:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFF0,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x05,
            .keeloq.manuf = "IL-100(Smart)"};
        break;
    case SetTypeStilmatic:
        // Seed carries the 12 bit discriminator: serial & 0xFFF by default, with 8/10/12 bit
        // rebrands selectable via Advanced Add Manually
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = key & 0x0FFFFFFF,
            .keeloq_seed.btn = 0x01,
            .keeloq_seed.cnt = 0x03,
            .keeloq_seed.seed = key & 0xFFF,
            .keeloq_seed.manuf = "Stilmatic"};
        break;
    case SetTypeSommer_FM476:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "FM476",
            .freq = 434420000,
            .keeloq.serial = (key & 0x0000FFFF) | 0x01700000,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Sommer"};
        break;
    case SetTypeSommer:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "FM12K",
            .freq = 434420000,
            .keeloq.serial = key & 0x0000FFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Sommer"};
        break;
    case SetTypeDTMNeo:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x000FFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x05,
            .keeloq.manuf = "DTM_Neo"};
        break;
    case SetTypeCAMESpace:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Came_Space"};
        break;
    case SetTypeCameAtomo:
        gen_info = (GenInfo){
            .type = GenCameAtomo,
            .mod = "AM650",
            .freq = 433920000,
            .came_atomo.serial = (key & 0x0FFFFFFF) | 0x10000000,
            .came_atomo.cnt = 0x03};
        break;
    case SetTypeBFTMitto:
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = key & 0x000FFFFF,
            .keeloq_seed.btn = 0x02,
            .keeloq_seed.cnt = 0x02,
            .keeloq_seed.seed = key & 0x000FFFFF,
            .keeloq_seed.manuf = "BFT"};
        break;
    case SetTypeErreka:
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = key & 0x000FFFFF,
            .keeloq_seed.btn = 0x02,
            .keeloq_seed.cnt = 0x02,
            .keeloq_seed.seed = key & 0x000FFFFF,
            .keeloq_seed.manuf = "Erreka"};
        break;
    case SetTypeAlutechAT4L:
        gen_info = (GenInfo){
            .type = GenAlutechAt4n,
            .mod = "AM650",
            .freq = 433920000,
            .alutech_at_4n.serial = (key & 0x00FFFFFF) | 0x1D000000,
            .alutech_at_4n.btn = 0x44,
            .alutech_at_4n.cnt = 0x03};
        break;
    case SetTypeAlutechAT4N:
        gen_info = (GenInfo){
            .type = GenAlutechAt4n,
            .mod = "AM650",
            .freq = 433920000,
            .alutech_at_4n.serial = (key & 0x000FFFFF) | 0x00100000,
            .alutech_at_4n.btn = 0x44,
            .alutech_at_4n.cnt = 0x03};
        break;
    case SetTypeSomfyTelis:
        gen_info = (GenInfo){
            .type = GenSomfyTelis,
            .mod = "AM650",
            .freq = 433420000,
            .somfy_telis.serial = key & 0x00FFFFFF,
            .somfy_telis.btn = 0x02,
            .somfy_telis.cnt = 0x03};
        break;
    case SetTypeSomfyKeytis:
        gen_info = (GenInfo){
            .type = GenSomfyKeytis,
            .mod = "AM650",
            .freq = 433420000,
            .somfy_keytis.serial = (key & 0x0000FFFF) | 0x00D50000,
            .somfy_keytis.btn = 0x04,
            .somfy_keytis.cnt = 0x03};
        break;
    case SetTypeKingGatesStylo4k:
        gen_info = (GenInfo){
            .type = GenKingGatesStylo4k,
            .mod = "AM650",
            .freq = 433920000,
            .kinggates_stylo_4k.serial = key & 0xFFFFFFFF,
            .kinggates_stylo_4k.btn = 0x0E,
            .kinggates_stylo_4k.cnt = 0x03};
        break;
    case SetTypeBenincaARC:
        gen_info = (GenInfo){
            .type = GenBenincaARC,
            .mod = "AM650",
            .freq = 433920000,
            .beninca_arc.serial = key & 0x00FFFFFF,
            .beninca_arc.btn = 0x02,
            .beninca_arc.cnt = 0x03};
        break;
    case SetTypeBelKorn:
        gen_info = (GenInfo){
            .type = GenBelKorn,
            .mod = "AM650",
            .freq = 433920000,
            // 36 bit serial, big endian; rand() only fills 31 bits so the top one is seeded too
            .belkorn.serial =
                {(uint8_t)((key >> 32) & 0x0F),
                 (uint8_t)(key >> 24),
                 (uint8_t)(key >> 16),
                 (uint8_t)(key >> 8),
                 (uint8_t)key},
            .belkorn.btn = 0x01, // one-hot: 0x01, 0x02, 0x04, 0x20
            .belkorn.cnt = 0x05};
        break;
    case SetTypeJarolift:
        gen_info = (GenInfo){
            .type = GenJarolift,
            .mod = "AM650",
            .freq = 433920000,
            .jarolift.serial = key & 0xFFFFF00,
            .jarolift.btn = 0x02,
            .jarolift.cnt = 0x03};
        break;
    case SetTypeDitecGOL4:
        gen_info = (GenInfo){
            .type = GenDitecGOL4,
            .mod = "AM650",
            .freq = 433920000,
            .ditec_gol4.serial = (key & 0x0000FFFF) | 0xCC090000,
            .ditec_gol4.btn = 0x01,
            .ditec_gol4.cnt = 0xC200};
        break;
    case SetTypeMotorline:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x0FFFFFFF,
            .keeloq.btn = 0x01,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Motorline"};
        break;
    case SetTypeDoorHan:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x0FFFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "DoorHan"};
        break;
    case SetTypeSuperrollo:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x0FFFFFFF,
            .keeloq.btn = 0x0A,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Superrollo"};
        break;
    case SetTypeNiceFlorS:
        gen_info = (GenInfo){
            .type = GenNiceFlorS,
            .mod = "AM650",
            .freq = 433920000,
            .nice_flor_s.serial = key & 0x0FFFFFFF,
            .nice_flor_s.btn = 0x01,
            .nice_flor_s.cnt = 0x03,
            .nice_flor_s.nice_one = false};
        break;
    case SetTypeNiceOne:
        gen_info = (GenInfo){
            .type = GenNiceFlorS,
            .mod = "AM650",
            .freq = 433920000,
            .nice_flor_s.serial = key & 0x0FFFFFFF,
            .nice_flor_s.btn = 0x01,
            .nice_flor_s.cnt = 0x03,
            .nice_flor_s.nice_one = true};
        break;
    case SetTypeNiceOCode:
        gen_info = (GenInfo){
            .type = GenNiceFlorS,
            .mod = "AM650",
            .freq = 433920000,
            .nice_flor_s.serial = key & 0x0FFFFFFF,
            .nice_flor_s.btn = 0x01,
            // not 0x03 like the entries above: a receiver refuses a count far behind the
            // remotes it already holds, which an O-Code remote has to clear to enrol itself
            .nice_flor_s.cnt = 0xC089,
            // a made up installer code makes a remote of its own system; to join a gate
            // that is already installed, enter its code under Add Manually -> Advanced
            .nice_flor_s.ic = (uint16_t)rand(),
            .nice_flor_s.o_code = true};
        break;
    case SetTypeNiceOCodeOne:
        gen_info = (GenInfo){
            .type = GenNiceFlorS,
            .mod = "AM650",
            .freq = 433920000,
            .nice_flor_s.serial = key & 0x0FFFFFFF,
            .nice_flor_s.btn = 0x01,
            .nice_flor_s.cnt = 0xC089,
            .nice_flor_s.ic = (uint16_t)rand(),
            .nice_flor_s.o_code = true,
            .nice_flor_s.nice_one = true};
        break;
    case SetTypeNiceOCodeCert:
        /* Same remote, plus the receiver certificate it enrols itself with. Both the
         * installer code and the certificate have to be the gate's own, so this one
         * always walks the full chain and asks. */
        gen_info = (GenInfo){
            .type = GenNiceFlorS,
            .mod = "AM650",
            .freq = 433920000,
            .nice_flor_s.serial = key & 0x0FFFFFFF,
            .nice_flor_s.btn = 0x01,
            .nice_flor_s.cnt = 0xC089,
            .nice_flor_s.cert_wanted = true,
            .nice_flor_s.o_code = true,
            .nice_flor_s.nice_one = true};
        break;
    case SetTypeNiceSmilo:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "NICE_Smilo"};
        break;
    case SetTypeNiceMHouse:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x09,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "NICE_MHOUSE"};
        break;
    case SetTypeDeaMio:
        // Seed carries the 12 bit discriminator: serial & 0x3FF in the low 10 bits, the two OVR
        // bits above them. Advanced Add Manually asks for it so an original remote's bits can be
        // entered; the quick path sets both, as the remotes this was built from send
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = (key & 0x0FFFF000) | 0x00000869,
            .keeloq_seed.btn = 0x02,
            .keeloq_seed.cnt = 0x03,
            .keeloq_seed.seed = 0xC69,
            .keeloq_seed.manuf = "Dea_Mio"};
        break;
    case SetTypeGeniusBravo:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x09,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Genius_Bravo"};
        break;
    case SetTypeJCM:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "JCM_Tech"};
        break;
    case SetTypeNovoferm:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x0000FFFF) | 0x018F0000,
            .keeloq.btn = 0x01,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Novoferm"};
        break;
    case SetTypeHormannEcoStar:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x000FFFFF) | 0x02200000,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "EcoStar"};
        break;
    case SetTypeCardinS449FM:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "FM12K",
            .freq = 433920000,
            .keeloq.serial = (key & 0x000FFFFF),
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Cardin_S449"};
        break;
    case SetTypePujol:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Pujol"};
        break;
    case SetTypeET_Blue:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "ET_Blue"};
        break;
    case SetTypeET_Blue_Mix:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "ET_Blue_Mix"};
        break;
    case SetTypeATA_PTX4:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "ATA_PTX4"};
        break;
    case SetTypePujol_Vario:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Pujol_Vario"};
        break;
    case SetTypeSeav:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Seav"};
        break;
    case SetTypePecinin:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Pecinin"};
        break;
    case SetTypeRosh:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Rosh"};
        break;
    case SetTypeRossi:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Rossi"};
        break;
    case SetTypeWisniowski:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Wisniowski"};
        break;
    case SetTypeFadini:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Fadini"};
        break;
    case SetTypeMc_Garcia:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Mc_Garcia"};
        break;
    case SetTypeClemsa_Mutancode:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Clemsa_Mutancode"};
        break;
    case SetTypeDoormatic:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Doormatic"};
        break;
    case SetTypeElvox:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Elvox"};
        break;
    case SetTypeVerex:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x00FFFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Verex"};
        break;
    case SetTypeFaacFix:
        // Seed carries the 12 bit discriminator: serial & 0x3FF below both OVR bits, set
        gen_info = (GenInfo){
            .type = GenKeeloqSeed,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq_seed.serial = (key & 0x0FFFFFFF),
            .keeloq_seed.btn = 0x02,
            .keeloq_seed.cnt = 0x03,
            .keeloq_seed.seed = (key & 0x3FF) | 0xC00,
            .keeloq_seed.manuf = "FAAC_FIX"};
        break;
    case SetTypeFAACRCXT:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = (key & 0x0000FFFF) | 0x00100000,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "FAAC_RC,XT"};
        break;
    case SetTypeNormstahl:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x0000FFFF,
            .keeloq.btn = 0x04,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "Normstahl"};
        break;
    case SetTypeHCS101:
        gen_info = (GenInfo){
            .type = GenKeeloq,
            .mod = "AM650",
            .freq = 433920000,
            .keeloq.serial = key & 0x000FFFFF,
            .keeloq.btn = 0x02,
            .keeloq.cnt = 0x03,
            .keeloq.manuf = "HCS101"};
        break;
    case SetTypeSecPlus_v1:
        gen_info = (GenInfo){.type = GenSecPlus1, .mod = "AM650", .freq = 433920000};
        break;
    case SetTypeSecPlus_v2:
        gen_info = (GenInfo){
            .type = GenSecPlus2,
            .mod = "AM650",
            .freq = 433920000,
            .sec_plus_2.serial = (key & 0x7FFFF3FC), // 850LM pairing
            .sec_plus_2.btn = 0x68,
            .sec_plus_2.cnt = 0xE500000};
        break;
    case SetTypePhoenix_V2:
        gen_info = (GenInfo){
            .type = GenPhoenixV2,
            .mod = "AM650",
            .freq = 433920000,
            .phoenix_v2.serial = (key & 0x0FFFFFFF) | 0xB0000000,
            .phoenix_v2.cnt = 0x025D};
        break;
    case SetTypeProteco:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_PROTECO_NAME,
            // TX3: low 2 bits are the button, A (gate) = 0x2, B = 0x0, C = 0x1
            .data.key = (key & 0x00FFFFFC) | 0x2,
            .data.bits = 24};
        break;
    case SetTypePrastel:
        gen_info = (GenInfo){
            .type = GenPrastel,
            .mod = "AM650",
            .freq = 433920000,
            // the frame only carries 21 bits of the serial
            .prastel.serial = key & SUBGHZ_PROTOCOL_PRASTEL_SERIAL_MASK,
            .prastel.btn = 0x01,
            .prastel.cnt = 0x03};
        break;
    case SetTypePPA:
        gen_info = (GenInfo){
            .type = GenPPA,
            .mod = "AM650",
            .freq = 433920000,
            .ppa.serial = key & SUBGHZ_PROTOCOL_PPA_SERIAL_MASK,
            .ppa.btn = 0x01,
            .ppa.cnt = 0x01};
        break;
    case SetTypeHoltekHT6P20B:
        gen_info = (GenInfo){
            .type = GenData,
            .mod = "AM650",
            .freq = 433920000,
            .data.name = SUBGHZ_PROTOCOL_HOLTEK_HT6P20B_NAME,
            .data.key = ((key & SUBGHZ_PROTOCOL_HOLTEK_HT6P20B_SERIAL_MASK) << 6) | 0x15,
            .data.bits = 28,
            .data.te = 500,
            .data.te_min = 270,
            .data.te_max = 700};
        break;
    case SetTypeNeroRadio:
        gen_info = (GenInfo){
            .type = GenNeroRadio,
            .mod = "AM650",
            .freq = 434420000,
            .nero_radio.serial = key & 0x00FFFFFF,
            .nero_radio.btn = 0x01,
            .nero_radio.flags = 0x04};
        break;
    case SetTypeAERF:
        gen_info = (GenInfo){
            .type = GenAERF,
            .mod = "AM650",
            .freq = 433920000,
            .aerf.serial = key & 0x0FFFFFFF,
            .aerf.btn = 0x02,
            .aerf.cnt = 0x03,
            .aerf.installer_byte = 0x00,
            .aerf.custom_byte = false};
        break;
    case SetTypeHoneywell5834:
        gen_info = (GenInfo){
            .type = GenHoneywell,
            .mod = "AM650",
            .freq = 345000000,
            // the button comes from the menu in the button scene
            .honeywell.serial = key & 0x000FFFFF};
        break;
    default:
        furi_crash("Not implemented");
        break;
    }
    *infos_dest = gen_info;
}
