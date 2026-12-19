#include "ducky_layout.h"
#include <furi_hal.h>
#include <storage/storage.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#define TAG "DuckyLayout"

static const struct {
    const char* alias;
    const char* stem;
} ducky_layout_aliases[] = {
    {"us", "en-US"}, {"en", "en-US"}, {"uk", "en-UK"}, {"gb", "en-UK"}, {"de", "de-DE"},
    {"fr", "fr-FR"}, {"es", "es-ES"}, {"it", "it-IT"}, {"be", "fr-BE"}, {"br", "pt-BR"},
    {"ca", "fr-CA"}, {"ch", "de-CH"}, {"cz", "cz_CS"}, {"cs", "cz_CS"}, {"dk", "da-DA"},
    {"da", "da-DA"}, {"fi", "fi-FI"}, {"hr", "hr-HR"}, {"hu", "hu-HU"}, {"jp", "ja-JP"},
    {"ja", "ja-JP"}, {"no", "nb-NO"}, {"nb", "nb-NO"}, {"nl", "nl-NL"}, {"pt", "pt-PT"},
    {"se", "sv-SE"}, {"sv", "sv-SE"}, {"si", "si-SI"}, {"sk", "sk-SK"}, {"tr", "tr-TR"},
    {"ba", "ba-BA"},
};

static bool ducky_layout_token_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

static void ducky_layout_set_default(uint16_t layout[DUCKY_LAYOUT_KEYS]) {
    memset(layout, 0, DUCKY_LAYOUT_KEYS * sizeof(uint16_t));
    memcpy(layout, hid_asciimap, MIN(sizeof(hid_asciimap), DUCKY_LAYOUT_KEYS * sizeof(uint16_t)));
}

static bool ducky_layout_read_file(uint16_t layout[DUCKY_LAYOUT_KEYS], const char* path) {
    bool loaded = false;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    uint8_t bytes[DUCKY_LAYOUT_KEYS * sizeof(uint16_t)];
    if(storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING) &&
       storage_file_size(file) == sizeof(bytes) &&
       storage_file_read(file, bytes, sizeof(bytes)) == sizeof(bytes)) {
        for(size_t i = 0; i < DUCKY_LAYOUT_KEYS; ++i) {
            layout[i] = bytes[2 * i] | ((uint16_t)bytes[2 * i + 1] << 8);
        }
        loaded = true;
    }
    storage_file_close(file);
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    return loaded;
}

bool ducky_layout_load(uint16_t layout[DUCKY_LAYOUT_KEYS], const char* path) {
    furi_check(layout);
    ducky_layout_set_default(layout);
    if(!path || !path[0]) return true; // explicit built-in en-US
    bool loaded = ducky_layout_read_file(layout, path);
    if(!loaded) FURI_LOG_W(TAG, "Invalid/missing .kl, using built-in en-US");
    return loaded;
}

bool ducky_layout_language(uint16_t layout[DUCKY_LAYOUT_KEYS], const char* argument) {
    furi_check(layout && argument);
    char code[33];
    size_t len = 0;
    while(*argument == ' ' || *argument == '\t')
        ++argument;
    while(ducky_layout_token_char(*argument) && len < sizeof(code) - 1) {
        code[len++] = *argument++;
    }
    code[len] = '\0';
    while(*argument == ' ' || *argument == '\t' || *argument == '\r' || *argument == '\n') {
        ++argument;
    }
    if(!len || *argument) {
        FURI_LOG_W(TAG, "Invalid DUCKY_LANG argument");
        return false;
    }

    const char* stem = code;
    for(size_t i = 0; i < COUNT_OF(ducky_layout_aliases); ++i) {
        if(strcasecmp(code, ducky_layout_aliases[i].alias) == 0) {
            stem = ducky_layout_aliases[i].stem;
            break;
        }
    }

    char path[sizeof(DUCKY_LAYOUT_ROOT) + sizeof(code) + 4];
    snprintf(path, sizeof(path), DUCKY_LAYOUT_ROOT "/%s.kl", stem);
    if(ducky_layout_read_file(layout, path)) {
        return true;
    }
    if(strcasecmp(stem, "en-US") == 0) {
        ducky_layout_set_default(layout);
        return true;
    }
    FURI_LOG_W(TAG, "Layout not found: %s", stem);
    return false;
}
