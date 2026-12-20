#ifndef BTREE_INTERNAL_H
#define BTREE_INTERNAL_H

#include <stdint.h>

#include "btree/layout.h"
#include "table.h"

uint32_t internal_node_get_num_keys(void *node);
void internal_node_set_num_keys(void *node, uint32_t num_keys);
uint32_t internal_node_get_right_child(void *node);
void internal_node_set_right_child(void *node, uint32_t page_num);
/* Start of cell cell_num, for whole-cell copies (memcpy). */
void *internal_node_cell(void *node, uint32_t cell_num);
uint32_t internal_node_get_key(void *node, uint32_t key_num);
void internal_node_set_key(void *node, uint32_t key_num, uint32_t key);
/* child_num == num_keys designates the right child. */
uint32_t internal_node_get_child(void *node, uint32_t child_num);
void internal_node_set_child(void *node, uint32_t child_num, uint32_t page_num);
uint32_t internal_node_child_page(void *node, uint32_t child_num);
void initialize_internal_node(void *node);
uint32_t internal_node_find_child(void *node, uint32_t key);
void update_internal_node_key(void *node, uint32_t old_key, uint32_t new_key);
void internal_node_insert(Table *table, uint32_t parent_page_num,
                          uint32_t child_page_num);
void internal_node_split_and_insert(Table *table, uint32_t node_page,
                                    uint32_t child_page);

#endif
