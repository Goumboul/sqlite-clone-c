#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "btree/integrity.h"
#include "btree/internal.h"
#include "btree/layout.h"
#include "btree/leaf.h"
#include "btree/node.h"

/*
 * Keys of a subtree must lie in (lower, upper]: lower is the key separating
 * it from its left neighbour, upper is the separator to its right. int64_t
 * lets -1 mean "no lower bound" and UINT32_MAX mean "no upper bound".
 *
 * Nothing here calls the B-tree helpers that exit() or dereference a page
 * number without checking it: a corrupt file must produce messages, not a
 * crash. Pages are only fetched after their number is checked against
 * page_count, so the pager never grows while walking.
 */
typedef struct {
    Pager *pager;
    uint32_t page_count;
    uint32_t problems;
    int leaf_depth; /* depth of the first leaf seen, -1 until then */
    bool visited[TABLE_MAX_PAGES];
} Checker;

static void report(Checker *checker, uint32_t page_num, const char *format,
                   ...)
{
    va_list args;

    checker->problems++;
    printf("page %" PRIu32 ": ", page_num);
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

static bool child_page_is_usable(Checker *checker, uint32_t parent,
                                 uint32_t child)
{
    if (child >= checker->page_count || child >= TABLE_MAX_PAGES) {
        report(checker, parent,
               "child page %" PRIu32 " is out of range (page_count is %" PRIu32
               ")",
               child, checker->page_count);
        return false;
    }
    if (checker->visited[child]) {
        report(checker, parent, "child page %" PRIu32 " is reached twice",
               child);
        return false;
    }
    return true;
}

static bool check_node(Checker *checker, uint32_t page_num, uint32_t depth,
                       int64_t lower, int64_t upper, uint32_t *max_key);

/* Returns true when the child is usable and *child_max holds its max key. */
static bool check_child(Checker *checker, uint32_t parent, uint32_t child,
                        uint32_t depth, int64_t lower, int64_t upper,
                        uint32_t *child_max)
{
    if (!child_page_is_usable(checker, parent, child)) {
        return false;
    }
    return check_node(checker, child, depth, lower, upper, child_max);
}

static bool check_leaf(Checker *checker, uint32_t page_num, void *node,
                       uint32_t depth, int64_t lower, int64_t upper,
                       uint32_t *max_key)
{
    uint32_t num_cells = leaf_node_get_num_cells(node);

    if (num_cells > LEAF_NODE_MAX_CELLS) {
        report(checker, page_num, "%" PRIu32 " cells, maximum is %d",
               num_cells, (int)LEAF_NODE_MAX_CELLS);
        return false;
    }
    if (num_cells == 0 && !is_node_root(node)) {
        report(checker, page_num, "leaf is empty");
        return false;
    }

    for (uint32_t i = 0; i < num_cells; i++) {
        uint32_t key = leaf_node_get_key(node, i);

        if (i > 0 && key <= leaf_node_get_key(node, i - 1)) {
            report(checker, page_num,
                   "keys are not sorted: %" PRIu32 " is not above %" PRIu32,
                   key, leaf_node_get_key(node, i - 1));
        }
        if ((int64_t)key <= lower || (int64_t)key > upper) {
            report(checker, page_num,
                   "key %" PRIu32 " is outside the range set by its parent",
                   key);
        }
    }

    if (checker->leaf_depth < 0) {
        checker->leaf_depth = (int)depth;
    } else if (checker->leaf_depth != (int)depth) {
        report(checker, page_num,
               "leaf at depth %" PRIu32 ", expected depth %d", depth,
               checker->leaf_depth);
    }

    if (num_cells == 0) {
        return false;
    }
    *max_key = leaf_node_get_key(node, num_cells - 1);
    return true;
}

static bool check_internal(Checker *checker, uint32_t page_num, void *node,
                           uint32_t depth, int64_t lower, int64_t upper,
                           uint32_t *max_key)
{
    uint32_t num_keys = internal_node_get_num_keys(node);
    int64_t child_lower = lower;
    uint32_t right_max = 0;

    if (num_keys > INTERNAL_NODE_MAX_CELLS) {
        report(checker, page_num, "%" PRIu32 " keys, maximum is %d", num_keys,
               (int)INTERNAL_NODE_MAX_CELLS);
        return false;
    }

    for (uint32_t i = 0; i < num_keys; i++) {
        uint32_t key = internal_node_get_key(node, i);
        uint32_t child = internal_node_get_child(node, i);
        uint32_t child_max = 0;

        if (i > 0 && key <= internal_node_get_key(node, i - 1)) {
            report(checker, page_num,
                   "keys are not sorted: %" PRIu32 " is not above %" PRIu32,
                   key, internal_node_get_key(node, i - 1));
        }
        if ((int64_t)key <= lower || (int64_t)key > upper) {
            report(checker, page_num,
                   "key %" PRIu32 " is outside the range set by its parent",
                   key);
        }

        /* Child i holds keys in (previous separator, key]. */
        if (check_child(checker, page_num, child, depth + 1, child_lower, key,
                        &child_max)
            && child_max != key) {
            report(checker, page_num,
                   "key %" PRIu32 " does not match max key %" PRIu32
                   " of child page %" PRIu32,
                   key, child_max, child);
        }
        child_lower = key;
    }

    /* The right child holds the keys above the last separator. */
    if (!check_child(checker, page_num, internal_node_get_right_child(node),
                     depth + 1, child_lower, upper, &right_max)) {
        return false;
    }
    *max_key = right_max;
    return true;
}

static bool check_node(Checker *checker, uint32_t page_num, uint32_t depth,
                       int64_t lower, int64_t upper, uint32_t *max_key)
{
    void *node = pager_get_page(checker->pager, page_num);
    uint8_t type = *node_u8(node, NODE_TYPE_OFFSET);

    checker->visited[page_num] = true;
    if (type == NODE_LEAF) {
        return check_leaf(checker, page_num, node, depth, lower, upper,
                          max_key);
    }
    if (type == NODE_INTERNAL) {
        return check_internal(checker, page_num, node, depth, lower, upper,
                              max_key);
    }
    report(checker, page_num, "unknown node type %d", (int)type);
    return false;
}

uint32_t integrity_check(Pager *pager, uint32_t root_page_num)
{
    Checker checker;
    uint32_t unused_max = 0;

    memset(&checker, 0, sizeof(checker));
    checker.pager = pager;
    checker.page_count = pager->num_pages;
    checker.leaf_depth = -1;
    check_node(&checker, root_page_num, 0, -1, UINT32_MAX, &unused_max);
    return checker.problems;
}
