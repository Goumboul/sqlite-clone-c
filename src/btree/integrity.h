#ifndef BTREE_INTEGRITY_H
#define BTREE_INTEGRITY_H

#include <stdint.h>

#include "pager.h"

/*
 * Walks the whole tree from root_page_num and prints one line per problem:
 * "page N: <problem>". Returns the number of problems found (0 = healthy).
 * Read-only: it never changes the file.
 */
uint32_t integrity_check(Pager *pager, uint32_t root_page_num);

#endif
