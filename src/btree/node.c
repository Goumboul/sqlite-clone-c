#include "btree/node.h"

#include "btree/internal.h"
#include "btree/leaf.h"

NodeType get_node_type(void *node)
{
    return (NodeType)*node_u8(node, NODE_TYPE_OFFSET);
}

void set_node_type(void *node, NodeType type)
{
    *node_u8(node, NODE_TYPE_OFFSET) = (uint8_t)type;
}

bool is_node_root(void *node)
{
    return *node_u8(node, IS_ROOT_OFFSET) != 0;
}

void set_node_root(void *node, bool is_root)
{
    *node_u8(node, IS_ROOT_OFFSET) = is_root;
}

uint32_t node_get_parent(void *node)
{
    return read_u32(node, PARENT_POINTER_OFFSET);
}

void node_set_parent(void *node, uint32_t parent_page)
{
    write_u32(node, PARENT_POINTER_OFFSET, parent_page);
}

uint32_t get_unused_page_num(Pager *pager)
{
    return pager->num_pages;
}

uint32_t get_node_max_key(Pager *pager, void *node)
{
    if (get_node_type(node) == NODE_LEAF) {
        return leaf_node_get_key(node, leaf_node_get_num_cells(node) - 1);
    }
    void *right_child = pager_get_page(pager, internal_node_get_right_child(node));
    return get_node_max_key(pager, right_child);
}
