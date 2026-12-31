#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SWITCH_FILE_COUNT 4u
#define SWITCH_CHUNK      2048u

typedef struct {
    const char* name;
    uint32_t size;
    uint8_t sha256[32];
} SwitchFile;

typedef struct {
    const char* directory;
    const char* manifest;
    SwitchFile files[SWITCH_FILE_COUNT];
} SwitchPackage;

typedef struct {
    bool (*open)(void* context, const char* directory, const char* name, uint32_t size);
    size_t (*read)(void* context, uint8_t* buffer, size_t size);
    void (*close)(void* context);
    void (*progress)(void* context, uint32_t size);
    void* context;
} SwitchIo;

bool switch_check_file(
    const SwitchIo* io,
    const char* directory,
    const SwitchFile* file,
    uint8_t* buffer);
