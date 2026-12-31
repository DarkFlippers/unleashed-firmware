#include "subghz_history.h"
#include <lib/subghz/receiver.h>
#include <lib/subghz/blocks/custom_btn.h>
#include <lib/subghz/protocols/alutech_at_4n.h>
#include <lib/subghz/protocols/came.h>
#include <lib/subghz/protocols/came_twee.h>
#include <lib/subghz/protocols/faac_slh.h>
#include <lib/subghz/protocols/hcs362.h>
#include <lib/subghz/protocols/keeloq.h>
#include <lib/subghz/protocols/nice_flor_s.h>

#include <furi.h>

#define TAG "SubGhzHistory"

typedef struct {
    FuriString* item_str;
    FlipperFormat* flipper_string;
    const SubGhzProtocol* protocol;
    SubGhzRadioPreset* preset;
    DateTime datetime;
    uint8_t type;
} SubGhzHistoryItem;

ARRAY_DEF(SubGhzHistoryItemArray, SubGhzHistoryItem, M_POD_OPLIST) //-V658

#define M_OPL_SubGhzHistoryItemArray_t() ARRAY_OPLIST(SubGhzHistoryItemArray, M_POD_OPLIST)

typedef struct {
    SubGhzHistoryItemArray_t data;
} SubGhzHistoryStruct;

struct SubGhzHistory {
    uint32_t last_update_air_time;
    uint16_t last_index_write;
    uint8_t code_last_hash_data;
    bool code_last_hash_data_set;
    bool full;
    bool listed;
    SubGhzHistoryStruct* history;
};

SubGhzHistory* subghz_history_alloc(void) {
    SubGhzHistory* instance = malloc(sizeof(SubGhzHistory));
    instance->history = malloc(sizeof(SubGhzHistoryStruct));
    SubGhzHistoryItemArray_init(instance->history->data);
    instance->full = false;
    return instance;
}

void subghz_history_free(SubGhzHistory* instance) {
    furi_assert(instance);
    for
        M_EACH(item, instance->history->data, SubGhzHistoryItemArray_t) {
            furi_string_free(item->item_str);
            furi_string_free(item->preset->name);
            free(item->preset);
            flipper_format_free(item->flipper_string);
            item->type = 0;
        }
    SubGhzHistoryItemArray_clear(instance->history->data);
    free(instance->history);
    free(instance);
}

uint32_t subghz_history_get_frequency(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->preset->frequency;
}

SubGhzRadioPreset* subghz_history_get_radio_preset(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->preset;
}

const char* subghz_history_get_preset(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return furi_string_get_cstr(item->preset->name);
}

void subghz_history_reset(SubGhzHistory* instance) {
    furi_assert(instance);
    for
        M_EACH(item, instance->history->data, SubGhzHistoryItemArray_t) {
            furi_string_free(item->item_str);
            furi_string_free(item->preset->name);
            free(item->preset);
            flipper_format_free(item->flipper_string);
            item->type = 0;
        }
    SubGhzHistoryItemArray_reset(instance->history->data);
    subghz_txrx_tx_block_reserve(SUBGHZ_TX_MIN_FREE_BLOCK_DEFAULT);
    instance->full = false;
    instance->last_index_write = 0;
    instance->code_last_hash_data = 0;
    instance->code_last_hash_data_set = false;
    instance->last_update_air_time = 0;
}

// The held send block only has to cover the widest protocol still in the list
static size_t subghz_history_tx_block_need(SubGhzHistory* instance) {
    size_t need = SUBGHZ_TX_MIN_FREE_BLOCK_DEFAULT;
    for(size_t i = 0; i < SubGhzHistoryItemArray_size(instance->history->data); i++) {
        const size_t item_need = subghz_txrx_tx_block_need(
            SubGhzHistoryItemArray_get(instance->history->data, i)->protocol->name);
        if(item_need > need) need = item_need;
    }
    return need;
}

void subghz_history_delete_item(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);

    if(idx < SubGhzHistoryItemArray_size(instance->history->data)) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
        furi_string_free(item->item_str);
        furi_string_free(item->preset->name);
        free(item->preset);
        flipper_format_free(item->flipper_string);
        item->type = 0;
        SubGhzHistoryItemArray_remove_v(instance->history->data, idx, idx + 1);
        instance->last_index_write--;
        // Something real changed, so the next check measures the heap as it is now
        instance->full = false;
        subghz_txrx_tx_block_shrink(subghz_history_tx_block_need(instance));
    }
}

void subghz_history_set_listed(SubGhzHistory* instance, bool listed) {
    furi_assert(instance);
    instance->listed = listed;
    if(!listed) return;
    // A send can have taken the send block back out of the memory kept for the menu. Twice the
    // margin, because long names need more than was kept
    const size_t menu = instance->last_index_write * SUBGHZ_HISTORY_RESERVE_MENU;
    if(memmgr_get_free_heap() < menu + 2 * SUBGHZ_TX_BLOCK_LEAVE) {
        subghz_txrx_tx_block_drop();
    }
    // The screen over Read is closed and its memory is free again, so check without the slack
    instance->full = false;
}

bool subghz_history_is_listed(SubGhzHistory* instance) {
    furi_assert(instance);
    return instance->listed;
}

uint16_t subghz_history_get_item(SubGhzHistory* instance) {
    furi_assert(instance);
    return instance->last_index_write;
}

uint8_t subghz_history_get_type_protocol(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->type;
}

const SubGhzProtocol* subghz_history_get_protocol(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->protocol;
}

DateTime subghz_history_get_datetime(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    if(item) {
        return item->datetime;
    } else {
        return (DateTime){};
    }
}

FlipperFormat* subghz_history_get_raw_data(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    if(item->flipper_string) {
        return item->flipper_string;
    } else {
        return NULL;
    }
}

// Is there a free block for the largest allocation one more signal of this type makes
static bool subghz_history_has_block_for(SubGhzHistory* instance, uint8_t type, size_t slack) {
    size_t block = (type == SubGhzProtocolTypeBinRAW) ? SUBGHZ_HISTORY_BLOCK_RAW :
                                                        SUBGHZ_HISTORY_BLOCK_ITEM;
    // A list without a free slot is copied to one of twice the size, which can end up in the
    // same block
    const size_t slots = SubGhzHistoryItemArray_capacity(instance->history->data);
    if(SubGhzHistoryItemArray_size(instance->history->data) == slots) {
        block += 2 * slots * sizeof(SubGhzHistoryItem);
    }
    // Only what the record itself asks for is measured here. Whether a send is still
    // possible is the send block's business and the popup's: a receiver that stops
    // receiving because a send might not fit is the wrong way round, and the block it
    // would be waiting for is one that dropping records cannot produce
    return subghz_txrx_tx_memory_available(block + slack);
}

static size_t subghz_history_reserve_for(SubGhzHistory* instance, uint8_t type) {
    size_t reserve = (type == SubGhzProtocolTypeBinRAW) ? SUBGHZ_HISTORY_RESERVE_RAW :
                                                          SUBGHZ_HISTORY_RESERVE_ITEM;
    if(!instance->listed) reserve += instance->last_index_write * SUBGHZ_HISTORY_RESERVE_MENU;
    return reserve;
}

// Is there heap left for one more signal of this type. The slack is what a history that
// already reads full has to get back before it reads otherwise
static bool subghz_history_has_room_for(SubGhzHistory* instance, uint8_t type, size_t slack) {
    return (memmgr_get_free_heap() >= subghz_history_reserve_for(instance, type) + slack) &&
           subghz_history_has_block_for(instance, type, slack);
}

// Widen the send block, unless the list would then read full before this signal is stored, or
// a signal of this type would no longer fit
static void subghz_history_tx_block_widen(SubGhzHistory* instance, size_t need, uint8_t type) {
    const size_t held = subghz_txrx_tx_block_size();
    if((need > held) && subghz_txrx_tx_block_reserve(need) &&
       (subghz_history_needs_heap(instance, SubGhzProtocolTypeStatic) ||
        !subghz_history_has_block_for(instance, type, 0))) {
        if(held != 0) {
            subghz_txrx_tx_block_reserve(held);
        } else {
            // The next RX start tries again and does not check that a signal still fits next to
            // it, so only for the default
            subghz_txrx_tx_block_drop();
            subghz_txrx_tx_block_shrink(SUBGHZ_TX_MIN_FREE_BLOCK_DEFAULT);
        }
    }
}

bool subghz_history_is_full(SubGhzHistory* instance, uint8_t type) {
    furi_assert(instance);
    if(instance->last_index_write >= SUBGHZ_HISTORY_CAPACITY) return true;
    instance->full = !subghz_history_has_room_for(
        instance, type, instance->full ? SUBGHZ_HISTORY_FULL_CLEAR_SLACK : 0);
    return instance->full;
}

bool subghz_history_needs_heap(SubGhzHistory* instance, uint8_t type) {
    furi_assert(instance);
    return memmgr_get_free_heap() < subghz_history_reserve_for(instance, type);
}

bool subghz_history_get_text_space_left(
    SubGhzHistory* instance,
    FuriString* output,
    uint8_t type,
    bool unlimited) {
    furi_assert(instance);
    if(!unlimited && subghz_history_is_full(instance, type)) {
        if(output != NULL) furi_string_printf(output, "   Memory is FULL");
        return true;
    }
    if(output != NULL) furi_string_printf(output, "%02u", instance->last_index_write);
    return false;
}

uint16_t subghz_history_get_last_index(SubGhzHistory* instance) {
    return instance->last_index_write;
}
void subghz_history_get_text_item_menu(SubGhzHistory* instance, FuriString* output, uint16_t idx) {
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    furi_string_set(output, item->item_str);
}

void subghz_history_get_time_item_menu(SubGhzHistory* instance, FuriString* output, uint16_t idx) {
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    DateTime* t = &item->datetime;
    furi_string_printf(output, "%.2d:%.2d:%.2d", t->hour, t->minute, t->second);
}

/* Several decoders carry more than one remote family, and each names the one it just decoded
 * on its info screen. The list has to agree, or the same remote reads as two different things
 * depending on where you look. Everything here is read from the serialized signal except the
 * SLH maker, which is resolved from the keystore and deliberately not written to the file. */
static void subghz_history_name_variant(
    FuriString* name,
    FlipperFormat* fff,
    SubGhzProtocolDecoderBase* decoder_base,
    FuriString* scratch) {
    const char* protocol = furi_string_get_cstr(name);
    uint32_t bits = 0;

    if(!flipper_format_rewind(fff) || !flipper_format_read_uint32(fff, "Bit", &bits, 1)) {
        bits = 0;
    }

    if(!strcmp(protocol, SUBGHZ_PROTOCOL_KEELOQ_NAME)) {
        if(flipper_format_rewind(fff) && flipper_format_read_string(fff, "Manufacture", scratch)) {
            uint32_t te = 0;
            if(flipper_format_rewind(fff) && flipper_format_read_uint32(fff, "TE", &te, 1) &&
               (te == KEELOQ_TE_FAST)) {
                furi_string_printf(name, "KL HR %s", furi_string_get_cstr(scratch));
            } else {
                furi_string_printf(name, "KL %s", furi_string_get_cstr(scratch));
            }
        }
    } else if(!strcmp(protocol, SUBGHZ_PROTOCOL_HCS362_NAME)) {
        if(flipper_format_rewind(fff) && flipper_format_read_string(fff, "Manufacture", scratch) &&
           (strcmp(furi_string_get_cstr(scratch), "Unknown") != 0)) {
            uint8_t seed = 0;
            if(!strcmp(furi_string_get_cstr(scratch), "AERF") && flipper_format_rewind(fff) &&
               flipper_format_read_hex(fff, "Seed", &seed, 1)) {
                furi_string_printf(name, "AERF [%02X]", seed);
            } else {
                furi_string_set(name, scratch);
            }
        } else {
            furi_string_set_str(name, "HCS362 Unknown");
        }
    } else if(!strcmp(protocol, SUBGHZ_PROTOCOL_FAAC_SLH_NAME)) {
        furi_string_set_str(name, subghz_protocol_decoder_faac_slh_get_variant_name(decoder_base));
    } else if(!strcmp(protocol, SUBGHZ_PROTOCOL_CAME_NAME)) {
        furi_string_set_str(name, subghz_protocol_came_get_variant_name((uint16_t)bits));
    } else if(!strcmp(protocol, SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME)) {
        uint8_t ic[2] = {0};
        uint32_t no_ic = 0;
        const bool o_code =
            (flipper_format_rewind(fff) && flipper_format_read_hex(fff, "IC", ic, sizeof(ic))) ||
            (flipper_format_rewind(fff) && flipper_format_read_uint32(fff, "No_IC", &no_ic, 1));
        furi_string_set_str(
            name, subghz_protocol_nice_flor_s_get_variant_name((uint16_t)bits, o_code));
    }
}

static bool subghz_history_is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

// Find "<key>[0x]<HEX>" bounded by whitespace/EOL (skips words like "Btn:left" or "Cnt:????")
static bool subghz_history_find_hex(
    const char* text,
    const char* key,
    const char** start_out,
    size_t* len_out) {
    const size_t klen = strlen(key);
    const char* p = text;
    while((p = strstr(p, key)) != NULL) {
        if((p == text) || (p[-1] == ' ') || (p[-1] == '\n') || (p[-1] == '\r')) {
            const char* v = p + klen;
            if((v[0] == '0') && ((v[1] == 'x') || (v[1] == 'X'))) v += 2;
            const char* end = v;
            while(subghz_history_is_hex(*end)) {
                end++;
            }
            if((end > v) &&
               ((*end == '\0') || (*end == ' ') || (*end == '\r') || (*end == '\n'))) {
                *start_out = v;
                *len_out = (size_t)(end - v);
                return true;
            }
        }
        p += klen;
    }
    return false;
}

static bool subghz_history_all_zeros(const char* s, size_t len) {
    for(size_t i = 0; i < len; i++) {
        if(s[i] != '0') return false;
    }
    return true;
}

static bool subghz_history_format_dynamic_item(
    SubGhzProtocolDecoderBase* decoder_base,
    FuriString* scratch,
    FuriString* out_item) {
    furi_string_reset(scratch);
    if(!subghz_protocol_decoder_base_get_string(decoder_base, scratch)) return false;
    subghz_custom_btns_reset();

    const char* text = furi_string_get_cstr(scratch);
    const char* id = NULL;
    size_t id_len = 0;
    bool from_fix = false;

    if(!subghz_history_find_hex(text, "Sn:", &id, &id_len) &&
       !subghz_history_find_hex(text, "Serial:", &id, &id_len) &&
       !subghz_history_find_hex(text, "Id:", &id, &id_len)) {
        if(!subghz_history_find_hex(text, "Fix:", &id, &id_len)) return false;
        from_fix = true;
    }

    const char* proto = decoder_base->protocol->name;
    // KeeLoq and HCS362 Fix is 4-bit btn + 28-bit serial; strip the button nibble to show actual Sn
    if(from_fix && (id_len == 8) &&
       (!strcmp(proto, SUBGHZ_PROTOCOL_KEELOQ_NAME) ||
        !strcmp(proto, SUBGHZ_PROTOCOL_HCS362_NAME))) {
        id++;
        id_len--;
    }

    const char* btn = NULL;
    size_t btn_len = 0;
    if(!subghz_history_find_hex(text, "Btn:", &btn, &btn_len)) {
        subghz_history_find_hex(text, "SwID:", &btn, &btn_len);
    }

    // Missing rainbow table/keystore causes decoders to zero both Sn and Btn; fall back to Key
    if(subghz_history_all_zeros(id, id_len) && (!btn || subghz_history_all_zeros(btn, btn_len))) {
        return false;
    }

    while(btn && (btn_len > 1) && (*btn == '0')) {
        btn++;
        btn_len--;
    }

    // \t lets receiver trim protocol name to keep Sn whole; \v keeps full name (Alutech AT-4N)
    const char sep = (!strcmp(proto, SUBGHZ_PROTOCOL_ALUTECH_AT_4N_NAME)) ? '\v' : '\t';
    if(btn) {
        furi_string_cat_printf(out_item, "%c%.*s/%.*s", sep, (int)id_len, id, (int)btn_len, btn);
    } else {
        furi_string_cat_printf(out_item, "%c%.*s", sep, (int)id_len, id);
    }
    return true;
}

bool subghz_history_add_to_history(
    SubGhzHistory* instance,
    void* context,
    SubGhzRadioPreset* preset,
    uint32_t air_time) {
    furi_assert(instance);
    furi_assert(context);

    SubGhzProtocolDecoderBase* decoder_base = context;
    if(subghz_history_is_full(instance, decoder_base->protocol->type)) return false;

    uint8_t code_hash_data = subghz_protocol_decoder_base_get_hash_data(decoder_base);
    //the "have we seen anything at all" flag matters: without it a signal whose hash is
    //zero would match the value the filter starts out with and never reach the history
    //
    //the window is measured in air time, not wall time. a transmitter repeats its frame
    //for as long as the button is held, and the decoders only report a frame once they
    //see the gap that ends it - for the last repeat of a burst that gap is the silence
    //afterwards, which is not measured until the receiver picks up an edge again, so the
    //repeat can be reported seconds after it was actually sent. air time counts what was
    //decoded, so it puts the repeat right next to the ones before it
    if(instance->code_last_hash_data_set && (instance->code_last_hash_data == code_hash_data) &&
       ((air_time - instance->last_update_air_time) < 500)) {
        instance->last_update_air_time = air_time;
        return false;
    }

    // Widen the held block so this signal stays sendable. A repeat that was just suppressed
    // never gets here, so it cannot widen it for a record nobody keeps. Failing is allowed:
    // the record is kept either way and the send says so if it comes to that, which beats
    // turning away signals over a block no amount of deleting can produce. The next signal
    // tries again
    subghz_history_tx_block_widen(
        instance, subghz_history_tx_block_need(instance), decoder_base->protocol->type);
    subghz_history_tx_block_widen(
        instance,
        subghz_txrx_tx_block_need(decoder_base->protocol->name),
        decoder_base->protocol->type);

    instance->code_last_hash_data = code_hash_data;
    instance->code_last_hash_data_set = true;
    instance->last_update_air_time = air_time;

    FuriString* text = furi_string_alloc();
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_push_raw(instance->history->data);
    item->preset = malloc(sizeof(SubGhzRadioPreset));
    // Per-signal, so a protocol with more than one frame format gets the right icon
    item->type = subghz_protocol_decoder_base_get_type(decoder_base);
    item->protocol = decoder_base->protocol;
    item->preset->frequency = preset->frequency;
    item->preset->name = furi_string_alloc();
    furi_string_set(item->preset->name, preset->name);
    item->preset->data = preset->data;
    item->preset->data_size = preset->data_size;
    furi_hal_rtc_get_datetime(&item->datetime);

    item->item_str = furi_string_alloc_set(decoder_base->protocol->name);
    item->flipper_string = flipper_format_string_alloc();
    subghz_protocol_decoder_base_serialize(decoder_base, item->flipper_string, preset);

    flipper_format_rewind(item->flipper_string);
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if(!flipper_format_read_hex(item->flipper_string, "Key", key_data, sizeof(uint64_t))) {
        FURI_LOG_D(TAG, "No Key");
    }
    uint64_t data = 0;
    for(uint8_t i = 0; i < sizeof(uint64_t); i++) {
        data = (data << 8) | key_data[i];
    }
    subghz_history_name_variant(item->item_str, item->flipper_string, decoder_base, text);
    const bool show_sn = (item->type == SubGhzProtocolTypeDynamic) ||
                         !strcmp(decoder_base->protocol->name, SUBGHZ_PROTOCOL_CAME_TWEE_NAME);
    if(show_sn && subghz_history_format_dynamic_item(decoder_base, text, item->item_str)) {
        // Added Sn[/Btn]
    } else if(data >> 32) {
        furi_string_cat_printf(
            item->item_str, " %lX%08lX", (uint32_t)(data >> 32), (uint32_t)data);
    } else if(data != 0) {
        furi_string_cat_printf(item->item_str, " %lX", (uint32_t)data);
    }

    furi_string_free(text);
    instance->last_index_write++;
    return true;
}
