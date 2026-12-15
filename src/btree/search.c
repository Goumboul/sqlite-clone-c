#include "btree/btree.h"
#include "btree/internal.h"
#include "btree/leaf.h"
#include "btree/node.h"

Cursor *node_find(Table *table, uint32_t page_num, uint32_t key)
{
    void *node = pager_get_page(table->pager, page_num);

    if (get_node_type(node) == NODE_LEAF) {
        return leaf_node_find(table, page_num, key);
    }

    uint32_t child_page = internal_node_child_page(
        node, internal_node_find_child(node, key));
    return node_find(table, child_page, key);
}

uint32_t btree_insert_page_budget(Table *table)
{
    uint32_t internal_levels = 0;
    void *node = pager_get_page(table->pager, table->root_page_num);

    while (get_node_type(node) == NODE_INTERNAL) {
        internal_levels++;
        node = pager_get_page(table->pager, internal_node_child_page(node, 0));
    }
    return internal_levels + 2;
}
