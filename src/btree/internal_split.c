#include <stdbool.h>

#include "btree/internal.h"
#include "btree/node.h"
#include "btree/root.h"

typedef struct {
    uint32_t left_page;
    uint32_t sibling_page;
    uint32_t parent_page;
    bool splitting_root;
} InternalSplit;

static void internal_node_move_upper_half(Table *table, void *node,
                                          uint32_t sibling_page)
{
    internal_node_insert(table, sibling_page,
                         internal_node_get_right_child(node));
    internal_node_set_right_child(node, INVALID_PAGE_NUM);

    for (uint32_t i = INTERNAL_NODE_MAX_CELLS - 1;
         i > INTERNAL_NODE_MAX_CELLS / 2; i--) {
        internal_node_insert(table, sibling_page,
                             internal_node_child_page(node, i));
        internal_node_set_num_keys(node,
                                   internal_node_get_num_keys(node) - 1);
    }
}

static void internal_node_promote_middle_child(void *node)
{
    uint32_t num_keys = internal_node_get_num_keys(node);

    internal_node_set_right_child(
        node, internal_node_child_page(node, num_keys - 1));
    internal_node_set_num_keys(node, num_keys - 1);
}

static InternalSplit internal_split_begin(Table *table, uint32_t node_page)
{
    Pager *pager = table->pager;
    void *node = pager_get_page(pager, node_page);
    InternalSplit split = {
        .left_page = node_page,
        .sibling_page = get_unused_page_num(pager),
        .splitting_root = is_node_root(node),
    };

    if (split.splitting_root) {
        create_new_root(table, split.sibling_page);
        split.parent_page = table->root_page_num;
        void *root = pager_get_page(pager, split.parent_page);
        split.left_page = internal_node_child_page(root, 0);
    } else {
        split.parent_page = node_get_parent(node);
        initialize_internal_node(pager_get_page(pager, split.sibling_page));
    }
    return split;
}

static void internal_split_finish(Table *table, const InternalSplit *split,
                                  uint32_t left_old_max)
{
    Pager *pager = table->pager;
    void *parent = pager_get_page(pager, split->parent_page);
    void *left = pager_get_page(pager, split->left_page);

    update_internal_node_key(parent, left_old_max,
                             get_node_max_key(pager, left));
    if (!split->splitting_root) {
        internal_node_insert(table, split->parent_page, split->sibling_page);
    }
}

void internal_node_split_and_insert(Table *table, uint32_t node_page,
                                    uint32_t child_page)
{
    Pager *pager = table->pager;
    uint32_t node_old_max =
        get_node_max_key(pager, pager_get_page(pager, node_page));
    uint32_t child_max =
        get_node_max_key(pager, pager_get_page(pager, child_page));
    InternalSplit split = internal_split_begin(table, node_page);

    void *left = pager_get_page(pager, split.left_page);
    internal_node_move_upper_half(table, left, split.sibling_page);
    internal_node_promote_middle_child(left);

    uint32_t left_max = get_node_max_key(pager, left);
    uint32_t destination =
        child_max < left_max ? split.left_page : split.sibling_page;
    internal_node_insert(table, destination, child_page);

    internal_split_finish(table, &split, node_old_max);
}
