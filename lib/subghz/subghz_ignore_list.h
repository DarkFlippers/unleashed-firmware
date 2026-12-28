/**
 * @file subghz_ignore_list.h
 * @brief The user's list of protocols that Read does not show
 *
 * Nothing applies the list on its own, and the ON/OFF switch of Read is not part of it: an app
 * has to ask, and needs a switch of its own. An app that waits for one protocol would break if
 * the user ignores that protocol in Read.
 */
#pragma once

#include "registry.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Plain text without BOM or zero bytes, one protocol name per line. Names this firmware does not
 * know are skipped: if you write the file, keep those lines and put them last. Read cannot edit a
 * file with more than 512 bytes of them */
#define SUBGHZ_IGNORE_LIST_PATH EXT_PATH("subghz/assets/ignored_protocols.txt")

typedef struct SubGhzIgnoreList SubGhzIgnoreList;

/** Allocate the list and fill it from the file on the SD card
 *
 * No file or a read error is not reported: the list is then empty, or ends at the error. The five
 * old "Ignore ..." options of Read are not in the file until Read has saved the list once.
 *
 * @return     SubGhzIgnoreList* instance
 */
SubGhzIgnoreList* subghz_ignore_list_alloc(void);

/** Free the list. Does not save it
 *
 * Stop RX first if your receiver callback uses the list.
 *
 * @param      instance  SubGhzIgnoreList* instance
 */
void subghz_ignore_list_free(SubGhzIgnoreList* instance);

/** Is this protocol on the list?
 *
 * Safe to call from the receiver callback while another thread changes the list.
 *
 * @param      instance  SubGhzIgnoreList* instance
 * @param      protocol  protocol from subghz_protocol_registry. Any other, or NULL, is never on the list
 * @return     true if it is
 */
bool subghz_ignore_list_get(const SubGhzIgnoreList* instance, const SubGhzProtocol* protocol);

/** Put a protocol on the list or take it off, in memory only
 *
 * @param      instance  SubGhzIgnoreList* instance
 * @param      protocol  protocol from subghz_protocol_registry. Any other, or NULL, changes nothing
 * @param      ignored   true to put it on the list
 */
void subghz_ignore_list_set(
    SubGhzIgnoreList* instance,
    const SubGhzProtocol* protocol,
    bool ignored);

/** Is the list empty?
 *
 * @param      instance  SubGhzIgnoreList* instance
 * @return     true if no protocol is on it
 */
bool subghz_ignore_list_is_empty(const SubGhzIgnoreList* instance);

#ifdef __cplusplus
}
#endif
