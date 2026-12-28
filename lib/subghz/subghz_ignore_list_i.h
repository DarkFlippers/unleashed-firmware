#pragma once

#include "subghz_ignore_list.h"

#ifdef __cplusplus
extern "C" {
#endif

/** subghz_ignore_list_alloc() for another file. The tests must not touch the user's own */
SubGhzIgnoreList* subghz_ignore_list_alloc_from(const char* path);

#ifdef __cplusplus
}
#endif
