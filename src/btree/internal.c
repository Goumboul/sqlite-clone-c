#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btree/internal.h"
#include "btree/node.h"

uint32_t internal_node_get_num_keys(void *node)
{
    return read_u32(node, INTERNAL_NODE_NUM_KEYS_OFFSET);
}

void internal_node_set_num_keys(void *node, uint32_t num_keys)
{
    write_u32(node, INTERNAL_NODE_NUM_KEYS_OFFSET, num_keys);
}

uint32_t internal_node_get_right_child(void *node)
{
    return read_u32(node, INTERNAL_NODE_RIGHT_CHILD_OFFSET);
}

void internal_node_set_right_child(void *node, uint32_t page_num)
{
    write_u32(node, INTERNAL_NODE_RIGHT_CHILD_OFFSET, page_num);
}

void *internal_node_cell(void *node, uint32_t cell_num)
{
    return node_at(node, INTERNAL_NODE_HEADER_SIZE
                             + cell_num * INTERNAL_NODE_CELL_SIZE);
}

uint32_t internal_node_get_key(void *node, uint32_t key_num)
{
    return read_u32(internal_node_cell(node, key_num), INTERNAL_NODE_CHILD_SIZE);
}

void internal_node_set_key(void *node, uint32_t key_num, uint32_t key)
{
    write_u32(internal_node_cell(node, key_num), INTERNAL_NODE_CHILD_SIZE, key);
}

uint32_t internal_node_get_child(void *node, uint32_t child_num)
{
    uint32_t num_keys = internal_node_get_num_keys(node);

    if (child_num > num_keys) {
        printf("Tried to access child_num %" PRIu32 " > num_keys %" PRIu32 "\n",
               child_num, num_keys);
        exit(EXIT_FAILURE);
    }
    if (child_num == num_keys) {
        return internal_node_get_right_child(node);
    }
    return read_u32(internal_node_cell(node, child_num), 0);
}

void internal_node_set_child(void *node, uint32_t child_num, uint32_t page_num)
{
    uint32_t num_keys = internal_node_get_num_keys(node);

    if (child_num > num_keys) {
        printf("Tried to access child_num %" PRIu32 " > num_keys %" PRIu32 "\n",
               child_num, num_keys);
        exit(EXIT_FAILURE);
    }
    if (child_num == num_keys) {
        internal_node_set_right_child(node, page_num);
        return;
    }
    write_u32(internal_node_cell(node, child_num), 0, page_num);
}

uint32_t internal_node_child_page(void *node, uint32_t child_num)
{
    uint32_t page_num = internal_node_get_child(node, child_num);

    if (page_num == INVALID_PAGE_NUM) {
        printf("Tried to access child %" PRIu32
               " of node, but was invalid page\n",
               child_num);
        exit(EXIT_FAILURE);
    }
    return page_num;
}

void initialize_internal_node(void *node)
{
    set_node_type(node, NODE_INTERNAL);
    set_node_root(node, false);
    internal_node_set_num_keys(node, 0);
    internal_node_set_right_child(node, INVALID_PAGE_NUM);
}

uint32_t internal_node_find_child(void *node, uint32_t key)
{
    uint32_t low = 0;
    uint32_t high = internal_node_get_num_keys(node);

    while (low != high) {
        uint32_t mid = (low + high) / 2;
        if (internal_node_get_key(node, mid) >= key) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return low;
}

void update_internal_node_key(void *node, uint32_t old_key, uint32_t new_key)
{
    internal_node_set_key(node, internal_node_find_child(node, old_key), new_key);
}

static void internal_node_append_rightmost(Table *table, void *parent,
                                           uint32_t old_right_page,
                                           uint32_t new_right_page)
{
    uint32_t num_keys = internal_node_get_num_keys(parent);
    void *old_right = pager_get_page(table->pager, old_right_page);

    internal_node_set_num_keys(parent, num_keys + 1);
    internal_node_set_child(parent, num_keys, old_right_page);
    internal_node_set_key(parent, num_keys, get_node_max_key(table->pager, old_right));
    internal_node_set_right_child(parent, new_right_page);
}

static void internal_node_insert_cell(void *parent, uint32_t index,
                                      uint32_t child_page,
                                      uint32_t child_max_key)
{
    uint32_t num_keys = internal_node_get_num_keys(parent);

    for (uint32_t i = num_keys; i > index; i--) {
        memcpy(internal_node_cell(parent, i), internal_node_cell(parent, i - 1),
               INTERNAL_NODE_CELL_SIZE);
    }
    internal_node_set_num_keys(parent, num_keys + 1);
    internal_node_set_child(parent, index, child_page);
    internal_node_set_key(parent, index, child_max_key);
}

void internal_node_insert(Table *table, uint32_t parent_page_num,
                          uint32_t child_page_num)
{
    Pager *pager = table->pager;
    void *parent = pager_get_page(pager, parent_page_num);
    void *child = pager_get_page(pager, child_page_num);
    uint32_t child_max_key = get_node_max_key(pager, child);
    uint32_t right_page = internal_node_get_right_child(parent);

    if (internal_node_get_num_keys(parent) >= INTERNAL_NODE_MAX_CELLS) {
        internal_node_split_and_insert(table, parent_page_num, child_page_num);
        return;
    }

    node_set_parent(child, parent_page_num);

    if (right_page == INVALID_PAGE_NUM) {
        internal_node_set_right_child(parent, child_page_num);
        return;
    }

    void *right_child = pager_get_page(pager, right_page);
    if (child_max_key > get_node_max_key(pager, right_child)) {
        internal_node_append_rightmost(table, parent, right_page,
                                       child_page_num);
    } else {
        uint32_t index = internal_node_find_child(parent, child_max_key);
        internal_node_insert_cell(parent, index, child_page_num, child_max_key);
    }
}
