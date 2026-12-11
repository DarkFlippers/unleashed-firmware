#include "mfkey32_logger.h"

#include <m-array.h>

#include <bit_lib/bit_lib.h>
#include <stream/stream.h>
#include <stream/buffered_file_stream.h>

#define TAG "Mfkey32Logger"

#define MFKEY32_LOGGER_MAX_NONCES_SAVED  (100)
// A reader cycling through up to 8 keys repeats each within 16 attempts: more pairs of one
// sector key only grow the log
#define MFKEY32_LOGGER_MAX_PAIRS_PER_KEY (8)

typedef struct {
    bool is_filled;
    uint32_t cuid;
    uint8_t sector_num;
    MfClassicKeyType key_type;
    uint32_t nt0;
    uint32_t nr0;
    uint32_t ar0;
    uint32_t nt1;
    uint32_t nr1;
    uint32_t ar1;
} Mfkey32LoggerParams;

ARRAY_DEF(Mfkey32LoggerParams, Mfkey32LoggerParams, M_POD_OPLIST); //-V658

struct Mfkey32Logger {
    uint32_t cuid;
    Mfkey32LoggerParams_t params_arr;
    size_t nonces_saves;
    size_t params_collected;
    size_t nonces_dropped;
    // Saturating count per sector, key type and outcome
    uint8_t auths[MF_CLASSIC_TOTAL_SECTORS_MAX][2][Mfkey32LoggerAuthNum];
};

Mfkey32Logger* mfkey32_logger_alloc(uint32_t cuid) {
    Mfkey32Logger* instance = malloc(sizeof(Mfkey32Logger));
    instance->cuid = cuid;
    Mfkey32LoggerParams_init(instance->params_arr);

    return instance;
}

void mfkey32_logger_free(Mfkey32Logger* instance) {
    furi_assert(instance);
    furi_assert(instance->params_arr);

    Mfkey32LoggerParams_clear(instance->params_arr);
    free(instance);
}

static bool mfkey32_logger_add_nonce_to_existing_params(
    Mfkey32Logger* instance,
    MfClassicAuthContext* auth_context) {
    bool nonce_added = false;
    do {
        if(Mfkey32LoggerParams_size(instance->params_arr) == 0) break;

        Mfkey32LoggerParams_it_t it;
        for(Mfkey32LoggerParams_it(it, instance->params_arr); !Mfkey32LoggerParams_end_p(it);
            Mfkey32LoggerParams_next(it)) {
            Mfkey32LoggerParams* params = Mfkey32LoggerParams_ref(it);
            if(params->is_filled) continue;

            uint8_t sector_num = mf_classic_get_sector_by_block(auth_context->block_num);
            if(params->sector_num != sector_num) continue;
            if(params->key_type != auth_context->key_type) continue;

            params->nt1 = bit_lib_bytes_to_num_be(auth_context->nt.data, sizeof(MfClassicNt));
            params->nr1 = bit_lib_bytes_to_num_be(auth_context->nr.data, sizeof(MfClassicNr));
            params->ar1 = bit_lib_bytes_to_num_be(auth_context->ar.data, sizeof(MfClassicAr));
            params->is_filled = true;

            instance->params_collected++;
            nonce_added = true;
            break;
        }

    } while(false);

    return nonce_added;
}

static size_t mfkey32_logger_get_key_pairs_num(
    Mfkey32Logger* instance,
    uint8_t sector_num,
    MfClassicKeyType key_type) {
    size_t pairs = 0;
    Mfkey32LoggerParams_it_t it;
    for(Mfkey32LoggerParams_it(it, instance->params_arr); !Mfkey32LoggerParams_end_p(it);
        Mfkey32LoggerParams_next(it)) {
        const Mfkey32LoggerParams* params = Mfkey32LoggerParams_cref(it);
        if((params->sector_num == sector_num) && (params->key_type == key_type)) pairs++;
    }

    return pairs;
}

void mfkey32_logger_add_nonce(Mfkey32Logger* instance, MfClassicAuthContext* auth_context) {
    furi_assert(instance);
    furi_assert(auth_context);

    if(mfkey32_logger_add_nonce_to_existing_params(instance, auth_context)) return;
    if(instance->nonces_saves >= MFKEY32_LOGGER_MAX_NONCES_SAVED) {
        instance->nonces_dropped++;
        return;
    }

    uint8_t sector_num = mf_classic_get_sector_by_block(auth_context->block_num);
    if(mfkey32_logger_get_key_pairs_num(instance, sector_num, auth_context->key_type) >=
       MFKEY32_LOGGER_MAX_PAIRS_PER_KEY) {
        return;
    }
    Mfkey32LoggerParams params = {
        .is_filled = false,
        .cuid = instance->cuid,
        .sector_num = sector_num,
        .key_type = auth_context->key_type,
        .nt0 = bit_lib_bytes_to_num_be(auth_context->nt.data, sizeof(MfClassicNt)),
        .nr0 = bit_lib_bytes_to_num_be(auth_context->nr.data, sizeof(MfClassicNr)),
        .ar0 = bit_lib_bytes_to_num_be(auth_context->ar.data, sizeof(MfClassicAr)),
    };
    Mfkey32LoggerParams_push_back(instance->params_arr, params);
    instance->nonces_saves++;
}

size_t mfkey32_logger_get_params_num(Mfkey32Logger* instance) {
    furi_assert(instance);

    return instance->params_collected;
}

typedef bool (*Mfkey32LoggerWriteLines)(Mfkey32Logger* instance, Stream* stream, FuriString* line);

static bool mfkey32_logger_save(
    Mfkey32Logger* instance,
    const char* path,
    FS_OpenMode open_mode,
    Mfkey32LoggerWriteLines write_lines) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    Stream* stream = buffered_file_stream_alloc(storage);
    FuriString* line = furi_string_alloc();

    bool saved = buffered_file_stream_open(stream, path, FSAM_WRITE, open_mode) &&
                 write_lines(instance, stream, line);

    furi_string_free(line);
    // The cache holds the tail: a failed write of it shows only here
    if(!buffered_file_stream_close(stream)) saved = false;
    stream_free(stream);
    furi_record_close(RECORD_STORAGE);

    return saved;
}

static bool
    mfkey32_logger_write_params(Mfkey32Logger* instance, Stream* stream, FuriString* line) {
    Mfkey32LoggerParams_it_t it;
    for(Mfkey32LoggerParams_it(it, instance->params_arr); !Mfkey32LoggerParams_end_p(it);
        Mfkey32LoggerParams_next(it)) {
        Mfkey32LoggerParams* params = Mfkey32LoggerParams_ref(it);
        if(!params->is_filled) continue;
        furi_string_printf(
            line,
            "Sec %d key %c cuid %08lx nt0 %08lx nr0 %08lx ar0 %08lx nt1 %08lx nr1 %08lx ar1 %08lx\n",
            params->sector_num,
            params->key_type == MfClassicKeyTypeA ? 'A' : 'B',
            params->cuid,
            params->nt0,
            params->nr0,
            params->ar0,
            params->nt1,
            params->nr1,
            params->ar1);
        if(stream_write_string(stream, line) != furi_string_size(line)) return false;
    }
    return true;
}

static bool
    mfkey32_logger_save_pairs(Mfkey32Logger* instance, const char* path, FS_OpenMode open_mode) {
    if(instance->nonces_dropped) {
        FURI_LOG_W(
            TAG,
            "%zu nonces dropped past the %d-nonce cap",
            instance->nonces_dropped,
            MFKEY32_LOGGER_MAX_NONCES_SAVED);
        // Reported by whichever save comes first, so an emulation saving twice reports once
        instance->nonces_dropped = 0;
    }
    return mfkey32_logger_save(instance, path, open_mode, mfkey32_logger_write_params);
}

bool mfkey32_logger_save_params(Mfkey32Logger* instance, const char* path) {
    furi_assert(instance);
    furi_assert(path);
    furi_assert(instance->params_collected > 0);
    furi_assert(instance->params_arr);

    return mfkey32_logger_save_pairs(instance, path, FSOM_OPEN_APPEND);
}

bool mfkey32_logger_replace_params(Mfkey32Logger* instance, const char* path) {
    furi_assert(instance);
    furi_assert(path);

    return mfkey32_logger_save_pairs(instance, path, FSOM_CREATE_ALWAYS);
}

void mfkey32_logger_note_auth(
    Mfkey32Logger* instance,
    const MfClassicAuthContext* auth_context,
    Mfkey32LoggerAuth auth) {
    furi_assert(instance);
    furi_assert(auth_context);
    furi_assert(auth < Mfkey32LoggerAuthNum);

    const uint8_t sector_num = mf_classic_get_sector_by_block(auth_context->block_num);
    uint8_t* count = &instance->auths[sector_num][auth_context->key_type][auth];
    if(*count < UINT8_MAX) (*count)++;
}

static bool mfkey32_logger_write_auths(Mfkey32Logger* instance, Stream* stream, FuriString* line) {
    for(size_t sector = 0; sector < MF_CLASSIC_TOTAL_SECTORS_MAX; sector++) {
        for(size_t key_type = 0; key_type < 2; key_type++) {
            const uint8_t* count = instance->auths[sector][key_type];
            if(!(count[Mfkey32LoggerAuthOk] | count[Mfkey32LoggerAuthFailed] |
                 count[Mfkey32LoggerAuthNestedFailed]))
                continue;

            furi_string_printf(
                line,
                "Sec %u key %c cuid %08lx ok %u failed %u nested_failed %u\n",
                sector,
                key_type == MfClassicKeyTypeA ? 'A' : 'B',
                instance->cuid,
                count[Mfkey32LoggerAuthOk],
                count[Mfkey32LoggerAuthFailed],
                count[Mfkey32LoggerAuthNestedFailed]);
            if(stream_write_string(stream, line) != furi_string_size(line)) return false;
        }
    }
    // Marks the file whole: a write cut short, as on a full SD, leaves it off
    return stream_write_cstring(stream, "End\n") == strlen("End\n");
}

bool mfkey32_logger_save_auths(Mfkey32Logger* instance, const char* path) {
    furi_assert(instance);
    furi_assert(path);

    return mfkey32_logger_save(instance, path, FSOM_CREATE_ALWAYS, mfkey32_logger_write_auths);
}

void mfkey32_logger_get_params_data(Mfkey32Logger* instance, FuriString* str) {
    furi_assert(instance);
    furi_assert(str);
    furi_assert(instance->params_collected > 0);

    furi_string_reset(str);
    Mfkey32LoggerParams_it_t it;
    for(Mfkey32LoggerParams_it(it, instance->params_arr); !Mfkey32LoggerParams_end_p(it);
        Mfkey32LoggerParams_next(it)) {
        Mfkey32LoggerParams* params = Mfkey32LoggerParams_ref(it);
        if(!params->is_filled) continue;

        char key_char = params->key_type == MfClassicKeyTypeA ? 'A' : 'B';
        furi_string_cat_printf(str, "Sector %d, key %c\n", params->sector_num, key_char);
    }
}
