#include <inttypes.h>
#include <stdio.h>

#include "btree/btree.h"
#include "btree/internal.h"
#include "btree/leaf.h"
#include "btree/node.h"

void print_constants(void)
{
    printf("ROW_SIZE: %d\n", (int)ROW_SIZE);
    printf("COMMON_NODE_HEADER_SIZE: %d\n", (int)COMMON_NODE_HEADER_SIZE);
    printf("LEAF_NODE_HEADER_SIZE: %d\n", (int)LEAF_NODE_HEADER_SIZE);
    printf("LEAF_NODE_CELL_SIZE: %d\n", (int)LEAF_NODE_CELL_SIZE);
    printf("LEAF_NODE_SPACE_FOR_CELLS: %d\n", (int)LEAF_NODE_SPACE_FOR_CELLS);
    printf("LEAF_NODE_MAX_CELLS: %d\n", (int)LEAF_NODE_MAX_CELLS);
}

static void indent(uint32_t level)
{
    for (uint32_t i = 0; i < level; i++) {
        printf("  ");
    }
}

static void print_leaf(void *node, uint32_t level)
{
    uint32_t num_keys = leaf_node_get_num_cells(node);

    indent(level);
    printf("- leaf (size %" PRIu32 ")\n", num_keys);
    for (uint32_t i = 0; i < num_keys; i++) {
        indent(level + 1);
        printf("- %" PRIu32 "\n", leaf_node_get_key(node, i));
    }
}

static void print_internal(Pager *pager, void *node, uint32_t level)
{
    uint32_t num_keys = internal_node_get_num_keys(node);

    indent(level);
    printf("- internal (size %" PRIu32 ")\n", num_keys);
    if (num_keys == 0) {
        return;
    }
    for (uint32_t i = 0; i < num_keys; i++) {
        print_tree(pager, internal_node_child_page(node, i), level + 1);
        indent(level + 1);
        printf("- key %" PRIu32 "\n", internal_node_get_key(node, i));
    }
    print_tree(pager, internal_node_get_right_child(node), level + 1);
}

void print_tree(Pager *pager, uint32_t page_num, uint32_t indentation_level)
{
    void *node = pager_get_page(pager, page_num);

    if (get_node_type(node) == NODE_LEAF) {
        print_leaf(node, indentation_level);
    } else {
        print_internal(pager, node, indentation_level);
    }
}
