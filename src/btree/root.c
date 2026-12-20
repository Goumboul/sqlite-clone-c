#include <string.h>

#include "btree/internal.h"
#include "btree/node.h"
#include "btree/root.h"

static void set_parent(Pager *pager, uint32_t child_page, uint32_t parent_page)
{
    node_set_parent(pager_get_page(pager, child_page), parent_page);
}

static void adopt_children(Table *table, void *node, uint32_t new_parent_page)
{
    uint32_t num_keys = internal_node_get_num_keys(node);

    for (uint32_t i = 0; i < num_keys; i++) {
        set_parent(table->pager, internal_node_child_page(node, i),
                   new_parent_page);
    }
    set_parent(table->pager, internal_node_get_right_child(node),
               new_parent_page);
}

void create_new_root(Table *table, uint32_t right_child_page_num)
{
    Pager *pager = table->pager;
    void *root = pager_get_page(pager, table->root_page_num);
    void *right_child = pager_get_page(pager, right_child_page_num);
    uint32_t left_child_page_num = get_unused_page_num(pager);
    void *left_child = pager_get_page(pager, left_child_page_num);

    if (get_node_type(root) == NODE_INTERNAL) {
        initialize_internal_node(right_child);
        initialize_internal_node(left_child);
    }

    memcpy(left_child, root, PAGE_SIZE);
    set_node_root(left_child, false);

    if (get_node_type(left_child) == NODE_INTERNAL) {
        adopt_children(table, left_child, left_child_page_num);
    }

    initialize_internal_node(root);
    set_node_root(root, true);
    internal_node_set_num_keys(root, 1);
    internal_node_set_child(root, 0, left_child_page_num);
    internal_node_set_key(root, 0, get_node_max_key(pager, left_child));
    internal_node_set_right_child(root, right_child_page_num);
    node_set_parent(left_child, table->root_page_num);
    node_set_parent(right_child, table->root_page_num);
}
