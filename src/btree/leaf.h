#ifndef BTREE_LEAF_H
#define BTREE_LEAF_H

#include <stdint.h>

#include "btree/layout.h"
#include "row.h"
#include "table.h"

uint32_t *leaf_node_num_cells(void *node);
uint32_t *leaf_node_next_leaf(void *node);
void *leaf_node_cell(void *node, uint32_t cell_num);
uint32_t *leaf_node_key(void *node, uint32_t cell_num);
void *leaf_node_value(void *node, uint32_t cell_num);
void initialize_leaf_node(void *node);
Cursor *leaf_node_find(Table *table, uint32_t page_num, uint32_t key);
void leaf_node_insert(Cursor *cursor, uint32_t key, Row *value);

#endif
