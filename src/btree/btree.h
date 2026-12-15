#ifndef BTREE_BTREE_H
#define BTREE_BTREE_H

#include <stdint.h>

#include "btree/internal.h"
#include "btree/layout.h"
#include "btree/leaf.h"
#include "btree/node.h"
#include "btree/root.h"
#include "pager.h"
#include "table.h"

Cursor *node_find(Table *table, uint32_t page_num, uint32_t key);
uint32_t btree_insert_page_budget(Table *table);
void print_constants(void);
void print_tree(Pager *pager, uint32_t page_num, uint32_t indentation_level);

#endif
