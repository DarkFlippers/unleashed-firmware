#include "name_generator.h"

#include <stdio.h>
#include <stdint.h>
#include <furi_hal_rtc.h>
#include <stdlib.h>
#include <stdbool.h>
#include <furi.h>

#define T_STALKER_C (1U << 0)
#define T_STALKER_I (1U << 1)
#define T_DIGGER_C  (1U << 2)
#define T_BUNKER    (1U << 3)
#define T_RADIATION (1U << 4)
#define T_POLISH_M  (1U << 5)
#define T_POLISH_F  (1U << 6)
#define T_ALL       0x7FU

#define NAME_GEN_STR(w, m)  w "\0"
#define NAME_GEN_MASK(w, m) (m),

#define NAME_GEN_LEFT_LIST(X)                                       \
    X("cheeky", T_STALKER_C)                                        \
    X("bandit", T_STALKER_C)                                        \
    X("marked", T_STALKER_C)                                        \
    X("rogue", T_STALKER_C)                                         \
    X("mutant", T_STALKER_C)                                        \
    X("psi", T_STALKER_C | T_STALKER_I)                             \
    X("anomalous", T_STALKER_I)                                     \
    X("deadly", T_STALKER_I)                                        \
    X("super", T_DIGGER_C)                                          \
    X("crazy", T_STALKER_C | T_DIGGER_C)                            \
    X("sneaky", T_STALKER_C | T_DIGGER_C)                           \
    X("tricky", T_STALKER_C | T_DIGGER_C)                           \
    X("shady", T_STALKER_C | T_DIGGER_C)                            \
    X("illegal", T_DIGGER_C | T_BUNKER)                             \
    X("secret", T_STALKER_I | T_BUNKER | T_RADIATION)               \
    X("lost", T_STALKER_C | T_STALKER_I | T_DIGGER_C)               \
    X("cursed", T_STALKER_C | T_STALKER_I | T_BUNKER | T_RADIATION) \
    X("ghost", T_DIGGER_C | T_RADIATION)                            \
    X("soviet", T_STALKER_C | T_BUNKER | T_RADIATION)               \
    X("rusty", T_BUNKER)                                            \
    X("damp", T_BUNKER)                                             \
    X("deep", T_BUNKER)                                             \
    X("dark", T_BUNKER)                                             \
    X("flooded", T_BUNKER)                                          \
    X("sealed", T_BUNKER)                                           \
    X("abandoned", T_BUNKER)                                        \
    X("silent", T_RADIATION)                                        \
    X("dead", T_RADIATION)                                          \
    X("toxic", T_STALKER_I | T_RADIATION)                           \
    X("glowing", T_STALKER_I | T_RADIATION)                         \
    X("nuclear", T_RADIATION)                                       \
    X("atomic", T_RADIATION)                                        \
    X("rad", T_RADIATION)                                           \
    X("spicy", T_STALKER_I | T_RADIATION)                           \
    X("not_great", T_RADIATION)                                     \
    X("oh_no", T_STALKER_I | T_DIGGER_C | T_BUNKER | T_RADIATION)   \
    X("kurwa", T_ALL)                                               \
    X("fajny", T_POLISH_M)                                          \
    X("gruby", T_POLISH_M)                                          \
    X("dziki", T_POLISH_M)                                          \
    X("mokry", T_POLISH_M)                                          \
    X("wielki", T_POLISH_M)                                         \
    X("maly", T_POLISH_M)                                           \
    X("zly", T_POLISH_M)                                            \
    X("glupi", T_POLISH_M)                                          \
    X("fajna", T_POLISH_F)                                          \
    X("gruba", T_POLISH_F)                                          \
    X("dzika", T_POLISH_F)                                          \
    X("mokra", T_POLISH_F)                                          \
    X("wielka", T_POLISH_F)                                         \
    X("mala", T_POLISH_F)                                           \
    X("zla", T_POLISH_F)

#define NAME_GEN_RIGHT_LIST(X)   \
    X("stalker", T_STALKER_C)    \
    X("breeky", T_STALKER_C)     \
    X("sidorovich", T_STALKER_C) \
    X("strelok", T_STALKER_C)    \
    X("borov", T_STALKER_C)      \
    X("monolit", T_STALKER_C)    \
    X("burer", T_STALKER_C)      \
    X("snork", T_STALKER_C)      \
    X("krovosos", T_STALKER_C)   \
    X("maslina", T_STALKER_I)    \
    X("artefact", T_STALKER_I)   \
    X("anomalia", T_STALKER_I)   \
    X("habar", T_STALKER_I)      \
    X("konserva", T_STALKER_I)   \
    X("tushenka", T_STALKER_I)   \
    X("aptechka", T_STALKER_I)   \
    X("antirad", T_STALKER_I)    \
    X("bolt", T_STALKER_I)       \
    X("vybros", T_STALKER_I)     \
    X("sus", T_DIGGER_C)         \
    X("digger", T_DIGGER_C)      \
    X("monter", T_DIGGER_C)      \
    X("zalaz", T_BUNKER)         \
    X("bunker", T_BUNKER)        \
    X("bombar", T_BUNKER)        \
    X("germa", T_BUNKER)         \
    X("kollektor", T_BUNKER)     \
    X("tunnel", T_BUNKER)        \
    X("shakhta", T_BUNKER)       \
    X("podval", T_BUNKER)        \
    X("duga", T_RADIATION)       \
    X("redforest", T_RADIATION)  \
    X("jupiter", T_RADIATION)    \
    X("yaniv", T_RADIATION)      \
    X("zona", T_RADIATION)       \
    X("graphite", T_RADIATION)   \
    X("reactor", T_RADIATION)    \
    X("geiger", T_RADIATION)     \
    X("roentgen", T_RADIATION)   \
    X("bobr", T_POLISH_M)        \
    X("chomik", T_POLISH_M)      \
    X("jez", T_POLISH_M)         \
    X("pingwin", T_POLISH_M)     \
    X("kot", T_POLISH_M)         \
    X("skunks", T_POLISH_M)      \
    X("szop", T_POLISH_M)        \
    X("borsuk", T_POLISH_M)      \
    X("szczur", T_POLISH_M)      \
    X("dzik", T_POLISH_M)        \
    X("gryzon", T_POLISH_M)      \
    X("wydra", T_POLISH_F)       \
    X("kapibara", T_POLISH_F)    \
    X("zaba", T_POLISH_F)        \
    X("foka", T_POLISH_F)

static const char name_generator_left[] = NAME_GEN_LEFT_LIST(NAME_GEN_STR);
static const uint8_t name_generator_left_mask[] = {NAME_GEN_LEFT_LIST(NAME_GEN_MASK)};
static const char name_generator_right[] = NAME_GEN_RIGHT_LIST(NAME_GEN_STR);
static const uint8_t name_generator_right_theme[] = {NAME_GEN_RIGHT_LIST(NAME_GEN_MASK)};

static __attribute__((noinline)) const char* name_generator_nth(const char* list, size_t index) {
    while(index--) {
        list += strlen(list) + 1;
    }
    return list;
}

void name_generator_make_auto_datetime(
    char* name,
    size_t max_name_size,
    const char* prefix,
    DateTime* custom_time) {
    if(furi_hal_rtc_is_flag_set(FuriHalRtcFlagDetailedFilename)) {
        name_generator_make_detailed_datetime(name, max_name_size, prefix, custom_time);
    } else {
        name_generator_make_random_prefixed(name, max_name_size, prefix);
    }
}

void name_generator_make_auto(char* name, size_t max_name_size, const char* prefix) {
    name_generator_make_auto_datetime(name, max_name_size, prefix, NULL);
}

void name_generator_make_auto_basic(char* name, size_t max_name_size, const char* prefix) {
    if(furi_hal_rtc_is_flag_set(FuriHalRtcFlagDetailedFilename)) {
        name_generator_make_detailed_datetime(name, max_name_size, prefix, NULL);
    } else {
        name_generator_make_random(name, max_name_size);
    }
}

void name_generator_make_random_prefixed(char* name, size_t max_name_size, const char* prefix) {
    furi_check(name);
    furi_check(max_name_size);

    size_t right_i = rand() % sizeof(name_generator_right_theme);
    uint8_t theme = name_generator_right_theme[right_i];

    size_t left_i = 0;
    size_t matches = 0;
    for(size_t i = 0; i < sizeof(name_generator_left_mask); i++) {
        if((name_generator_left_mask[i] & theme) && ((rand() % ++matches) == 0)) {
            left_i = i;
        }
    }

    snprintf(
        name,
        max_name_size,
        "%s%s%s_%s",
        prefix ? prefix : "",
        prefix ? "_" : "",
        name_generator_nth(name_generator_left, left_i),
        name_generator_nth(name_generator_right, right_i));

    if(islower((int)name[0])) name[0] = name[0] - 0x20;
}

void name_generator_make_random(char* name, size_t max_name_size) {
    name_generator_make_random_prefixed(name, max_name_size, NULL);
}

void name_generator_make_detailed_datetime(
    char* name,
    size_t max_name_size,
    const char* prefix,
    DateTime* custom_time) {
    furi_check(name);
    furi_check(max_name_size);

    DateTime dateTime;
    if(custom_time) {
        dateTime = *custom_time;
    } else {
        furi_hal_rtc_get_datetime(&dateTime);
    }

    const char* name_prefix = prefix ? prefix : "S";
    switch(furi_hal_rtc_get_locale_dateformat()) {
    case FuriHalRtcLocaleDateFormatDMY:
        snprintf(
            name,
            max_name_size,
            "%s-%.2d_%.2d_%.4d-%.2d_%.2d_%.2d",
            name_prefix,
            dateTime.day,
            dateTime.month,
            dateTime.year,
            dateTime.hour,
            dateTime.minute,
            dateTime.second);
        break;
    case FuriHalRtcLocaleDateFormatMDY:
        snprintf(
            name,
            max_name_size,
            "%s-%.2d_%.2d_%.4d-%.2d_%.2d_%.2d",
            name_prefix,
            dateTime.month,
            dateTime.day,
            dateTime.year,
            dateTime.hour,
            dateTime.minute,
            dateTime.second);
        break;
    case FuriHalRtcLocaleDateFormatYMD:
    default:
        snprintf(
            name,
            max_name_size,
            "%s-%.4d_%.2d_%.2d-%.2d_%.2d_%.2d",
            name_prefix,
            dateTime.year,
            dateTime.month,
            dateTime.day,
            dateTime.hour,
            dateTime.minute,
            dateTime.second);
        break;
    }

    // Set first symbol to upper case
    if(islower((int)name[0])) name[0] = name[0] - 0x20;
}

void name_generator_make_detailed(char* name, size_t max_name_size, const char* prefix) {
    name_generator_make_detailed_datetime(name, max_name_size, prefix, NULL);
}
