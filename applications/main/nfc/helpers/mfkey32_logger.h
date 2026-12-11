#pragma once

#include <nfc/protocols/mf_classic/mf_classic.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Mfkey32Logger Mfkey32Logger;

/** live: mfkey32_logger_note_auth() also queues each auth, for mfkey32_logger_take_live() on
 * another thread. A full queue drops it, and counts it */
Mfkey32Logger* mfkey32_logger_alloc(uint32_t cuid, bool live);

void mfkey32_logger_free(Mfkey32Logger* instance);

void mfkey32_logger_add_nonce(Mfkey32Logger* instance, MfClassicAuthContext* auth_context);

size_t mfkey32_logger_get_params_num(Mfkey32Logger* instance);

/** Appends the pairs collected to path; there must be at least one */
bool mfkey32_logger_save_params(Mfkey32Logger* instance, const char* path);

typedef enum {
    Mfkey32LoggerAuthOk,
    Mfkey32LoggerAuthFailed,
    Mfkey32LoggerAuthNestedFailed,

    Mfkey32LoggerAuthNum,
} Mfkey32LoggerAuth;

/** Notes how a reader's auth to the emulated card ended, for mfkey32_logger_save_emulation().
 * True if it went into an empty live queue: wake the taking thread then, and only then */
bool mfkey32_logger_note_auth(
    Mfkey32Logger* instance,
    const MfClassicAuthContext* auth_context,
    Mfkey32LoggerAuth auth);

/** A line per auth still queued, and the drop count if it grew; NULL if there is nothing to
 * say. Valid until the next call */
const FuriString* mfkey32_logger_take_live(Mfkey32Logger* instance);

/** Replaces path with the pairs collected, then a line per sector key a reader authenticated
 * to, counting each outcome (up to 255), then "End": a file without it was cut short. */
bool mfkey32_logger_save_emulation(Mfkey32Logger* instance, const char* path);

void mfkey32_logger_get_params_data(Mfkey32Logger* instance, FuriString* str);

#ifdef __cplusplus
}
#endif
