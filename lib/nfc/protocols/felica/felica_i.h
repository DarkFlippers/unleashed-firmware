#pragma once
#include <stdint.h>
#include <stddef.h>
#include "felica.h"

#include <lib/toolbox/simple_array.h>

extern const SimpleArrayConfig felica_service_array_cfg;
extern const SimpleArrayConfig felica_area_array_cfg;
extern const SimpleArrayConfig felica_public_block_array_cfg;
extern const SimpleArrayConfig felica_system_array_cfg;

void felica_system_init(FelicaSystem* system);
void felica_system_reset(FelicaSystem* system);
void felica_system_copy(FelicaSystem* system, const FelicaSystem* other);

// Signs first_block (8 bytes) and then length bytes of data
bool felica_calculate_mac(
    mbedtls_des3_context* ctx,
    const uint8_t* session_key,
    const uint8_t* rc,
    const uint8_t* first_block,
    const uint8_t* data,
    const size_t length,
    uint8_t* mac);

// felica_calculate_mac_write() is for the STATE block only
void felica_calculate_mac_write_block(
    mbedtls_des3_context* ctx,
    const uint8_t* session_key,
    const uint8_t* rc,
    const uint8_t* wcnt,
    uint8_t block_number,
    const uint8_t* data,
    uint8_t* mac);

bool felica_system_array_is_equal(const SimpleArray* instance, const SimpleArray* other);
