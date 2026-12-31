#include "package_check.h"
#include <mbedtls/sha256.h>
#include <string.h>

bool switch_check_file(
    const SwitchIo* io,
    const char* directory,
    const SwitchFile* file,
    uint8_t* buffer) {
    if(!io->open(io->context, directory, file->name, file->size)) return false;
    mbedtls_sha256_context ctx;
    uint8_t output[32];
    mbedtls_sha256_init(&ctx);
    bool success = mbedtls_sha256_starts(&ctx, 0) == 0;
    uint32_t remaining = file->size;
    while(success && remaining) {
        const size_t count = remaining < SWITCH_CHUNK ? remaining : SWITCH_CHUNK;
        success = io->read(io->context, buffer, count) == count &&
                  mbedtls_sha256_update(&ctx, buffer, count) == 0;
        if(success) {
            remaining -= count;
            io->progress(io->context, count);
        }
    }
    success = success && io->read(io->context, buffer, 1) == 0 &&
              mbedtls_sha256_finish(&ctx, output) == 0 &&
              memcmp(file->sha256, output, sizeof(output)) == 0;
    mbedtls_sha256_free(&ctx);
    io->close(io->context);
    return success;
}
