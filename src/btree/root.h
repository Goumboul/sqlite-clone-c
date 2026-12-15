#ifndef BTREE_ROOT_H
#define BTREE_ROOT_H

#include <stdint.h>

#include "table.h"

void create_new_root(Table *table, uint32_t right_child_page_num);

#endif
