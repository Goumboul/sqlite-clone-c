#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btree/internal.h"
#include "btree/leaf.h"
#include "btree/node.h"
#include "btree/root.h"

uint32_t leaf_node_get_num_cells(void *node)
{
    return read_u32(node, LEAF_NODE_NUM_CELLS_OFFSET);
}

void leaf_node_set_num_cells(void *node, uint32_t num_cells)
{
    write_u32(node, LEAF_NODE_NUM_CELLS_OFFSET, num_cells);
}

uint32_t leaf_node_get_next_leaf(void *node)
{
    return read_u32(node, LEAF_NODE_NEXT_LEAF_OFFSET);
}

void leaf_node_set_next_leaf(void *node, uint32_t page_num)
{
    write_u32(node, LEAF_NODE_NEXT_LEAF_OFFSET, page_num);
}

void *leaf_node_cell(void *node, uint32_t cell_num)
{
    return node_at(node,
                   LEAF_NODE_HEADER_SIZE + cell_num * LEAF_NODE_CELL_SIZE);
}

uint32_t leaf_node_get_key(void *node, uint32_t cell_num)
{
    return read_u32(leaf_node_cell(node, cell_num), LEAF_NODE_KEY_OFFSET);
}

void leaf_node_set_key(void *node, uint32_t cell_num, uint32_t key)
{
    write_u32(leaf_node_cell(node, cell_num), LEAF_NODE_KEY_OFFSET, key);
}

void *leaf_node_value(void *node, uint32_t cell_num)
{
    return node_at(leaf_node_cell(node, cell_num), LEAF_NODE_KEY_SIZE);
}

void initialize_leaf_node(void *node)
{
    set_node_type(node, NODE_LEAF);
    set_node_root(node, false);
    leaf_node_set_num_cells(node, 0);
    leaf_node_set_next_leaf(node, 0);
}

static uint32_t leaf_search_index(void *node, uint32_t key)
{
    uint32_t low = 0;
    uint32_t high = leaf_node_get_num_cells(node);

    while (low != high) {
        uint32_t mid = (low + high) / 2;
        uint32_t key_at_mid = leaf_node_get_key(node, mid);

        if (key == key_at_mid) {
            return mid;
        }
        if (key < key_at_mid) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return low;
}

static Cursor *new_cursor(Table *table, uint32_t page_num)
{
    Cursor *cursor = malloc(sizeof(Cursor));

    if (cursor == NULL) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    cursor->table = table;
    cursor->page_num = page_num;
    return cursor;
}

Cursor *leaf_node_find(Table *table, uint32_t page_num, uint32_t key)
{
    void *node = pager_get_page(table->pager, page_num);
    uint32_t num_cells = leaf_node_get_num_cells(node);
    uint32_t cell_num = leaf_search_index(node, key);

    Cursor *cursor = new_cursor(table, page_num);
    cursor->cell_num = cell_num;
    cursor->end_of_table = (cell_num >= num_cells);
    return cursor;
}

static void leaf_write_cell(void *node, uint32_t cell_num, uint32_t key,
                            Row *value)
{
    leaf_node_set_key(node, cell_num, key);
    serialize_row(value, leaf_node_value(node, cell_num));
}

static void leaf_distribute_cells(void *old_node, void *new_node,
                                  int32_t split_at, uint32_t key, Row *value)
{
    for (int32_t i = LEAF_NODE_MAX_CELLS; i >= 0; i--) {
        bool goes_right = i >= (int32_t)LEAF_NODE_LEFT_SPLIT_COUNT;
        void *dest = goes_right ? new_node : old_node;
        uint32_t dest_index = i % LEAF_NODE_LEFT_SPLIT_COUNT;

        if (i == split_at) {
            leaf_write_cell(dest, dest_index, key, value);
        } else {
            uint32_t source_index = (i > split_at) ? i - 1 : i;
            memcpy(leaf_node_cell(dest, dest_index),
                   leaf_node_cell(old_node, source_index), LEAF_NODE_CELL_SIZE);
        }
    }
}

static void leaf_split_update_parent(Table *table, void *old_node,
                                     uint32_t old_max, uint32_t new_page)
{
    uint32_t parent_page = node_get_parent(old_node);
    void *parent = pager_get_page(table->pager, parent_page);

    update_internal_node_key(parent, old_max,
                             get_node_max_key(table->pager, old_node));
    internal_node_insert(table, parent_page, new_page);
}

static void leaf_node_split_and_insert(Cursor *cursor, uint32_t key,
                                       Row *value)
{
    Table *table = cursor->table;
    void *old_node = pager_get_page(table->pager, cursor->page_num);
    uint32_t old_max = get_node_max_key(table->pager, old_node);
    uint32_t new_page = get_unused_page_num(table->pager);
    void *new_node = pager_get_page(table->pager, new_page);

    initialize_leaf_node(new_node);
    node_set_parent(new_node, node_get_parent(old_node));
    leaf_node_set_next_leaf(new_node, leaf_node_get_next_leaf(old_node));
    leaf_node_set_next_leaf(old_node, new_page);

    leaf_distribute_cells(old_node, new_node, (int32_t)cursor->cell_num, key,
                          value);
    leaf_node_set_num_cells(old_node, LEAF_NODE_LEFT_SPLIT_COUNT);
    leaf_node_set_num_cells(new_node, LEAF_NODE_RIGHT_SPLIT_COUNT);

    if (is_node_root(old_node)) {
        create_new_root(table, new_page);
    } else {
        leaf_split_update_parent(table, old_node, old_max, new_page);
    }
}

static void leaf_shift_cells_right(void *node, uint32_t cell_num)
{
    for (uint32_t i = leaf_node_get_num_cells(node); i > cell_num; i--) {
        memcpy(leaf_node_cell(node, i), leaf_node_cell(node, i - 1),
               LEAF_NODE_CELL_SIZE);
    }
}

void leaf_node_insert(Cursor *cursor, uint32_t key, Row *value)
{
    void *node = pager_get_page(cursor->table->pager, cursor->page_num);

    if (leaf_node_get_num_cells(node) >= LEAF_NODE_MAX_CELLS) {
        leaf_node_split_and_insert(cursor, key, value);
        return;
    }

    leaf_shift_cells_right(node, cursor->cell_num);
    leaf_node_set_num_cells(node, leaf_node_get_num_cells(node) + 1);
    leaf_write_cell(node, cursor->cell_num, key, value);
}
