#pragma once

#include <gui/view.h>
#include "../helpers/subghz_custom_event.h"

typedef struct SubGhzViewReceiverInfo SubGhzViewReceiverInfo;

typedef void (*SubGhzViewReceiverInfoCallback)(SubGhzCustomEvent event, void* context);

void subghz_view_receiver_info_set_callback(
    SubGhzViewReceiverInfo* instance,
    SubGhzViewReceiverInfoCallback callback,
    void* context);

SubGhzViewReceiverInfo* subghz_view_receiver_info_alloc(void);

void subghz_view_receiver_info_free(SubGhzViewReceiverInfo* instance);

View* subghz_view_receiver_info_get_view(SubGhzViewReceiverInfo* instance);

void subghz_view_receiver_info_set_data(
    SubGhzViewReceiverInfo* instance,
    const char* frequency_str,
    const char* modulation_str,
    const char* text,
    bool show_save,
    bool show_send,
    uint16_t history_idx,
    uint16_t history_total);

void subghz_view_receiver_info_set_error(
    SubGhzViewReceiverInfo* instance,
    uint16_t history_idx,
    uint16_t history_total);

void subghz_view_receiver_info_set_index(
    SubGhzViewReceiverInfo* instance,
    uint16_t history_idx,
    uint16_t history_total);

void subghz_view_receiver_info_reset(SubGhzViewReceiverInfo* instance);
