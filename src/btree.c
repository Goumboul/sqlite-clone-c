#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btree.h"

/* ------------------------------------------------------------------------
 * Raw node access
 * ------------------------------------------------------------------------ */

static void *at(void *base, size_t offset)
{
    return (char *)base + offset;
}

static uint8_t *node_u8(void *node, size_t offset)
{
    return at(node, offset);
}

static uint32_t *node_u32(void *node, size_t offset)
{
    return at(node, offset);
}

NodeType get_node_type(void *node)
{
    return (NodeType)*node_u8(node, NODE_TYPE_OFFSET);
}

void set_node_type(void *node, NodeType type)
{
    *node_u8(node, NODE_TYPE_OFFSET) = (uint8_t)type;
}

static bool is_node_root(void *node)
{
    return *node_u8(node, IS_ROOT_OFFSET) != 0;
}

void set_node_root(void *node, bool is_root)
{
    *node_u8(node, IS_ROOT_OFFSET) = is_root;
}

static uint32_t *node_parent(void *node)
{
    return node_u32(node, PARENT_POINTER_OFFSET);
}

static uint32_t get_unused_page_num(Pager *pager)
{
    /* Pages are only appended for now, so the next free page is num_pages. */
    return pager->num_pages;
}

/* ------------------------------------------------------------------------
 * Leaf node layout
 * ------------------------------------------------------------------------ */

uint32_t *leaf_node_num_cells(void *node)
{
    return node_u32(node, LEAF_NODE_NUM_CELLS_OFFSET);
}

uint32_t *leaf_node_next_leaf(void *node)
{
    return node_u32(node, LEAF_NODE_NEXT_LEAF_OFFSET);
}

void *leaf_node_cell(void *node, uint32_t cell_num)
{
    return at(node, LEAF_NODE_HEADER_SIZE + cell_num * LEAF_NODE_CELL_SIZE);
}

uint32_t *leaf_node_key(void *node, uint32_t cell_num)
{
    return leaf_node_cell(node, cell_num);
}

void *leaf_node_value(void *node, uint32_t cell_num)
{
    return at(leaf_node_cell(node, cell_num), LEAF_NODE_KEY_SIZE);
}

void initialize_leaf_node(void *node)
{
    set_node_type(node, NODE_LEAF);
    set_node_root(node, false);
    *leaf_node_num_cells(node) = 0;
    *leaf_node_next_leaf(node) = 0; /* 0 means no sibling */
}

/* ------------------------------------------------------------------------
 * Internal node layout
 * ------------------------------------------------------------------------ */

static uint32_t *internal_node_num_keys(void *node)
{
    return node_u32(node, INTERNAL_NODE_NUM_KEYS_OFFSET);
}

static uint32_t *internal_node_right_child(void *node)
{
    return node_u32(node, INTERNAL_NODE_RIGHT_CHILD_OFFSET);
}

/* Each cell is a child page number followed by its key. */
static uint32_t *internal_node_cell(void *node, uint32_t cell_num)
{
    return node_u32(node, INTERNAL_NODE_HEADER_SIZE
                              + cell_num * INTERNAL_NODE_CELL_SIZE);
}

static uint32_t *internal_node_key(void *node, uint32_t key_num)
{
    return at(internal_node_cell(node, key_num), INTERNAL_NODE_CHILD_SIZE);
}

/*
 * Slot holding the page number of child `child_num`. Slot `num_keys` is the
 * right child. Use this for writes: the slot may not have been written yet.
 */
static uint32_t *internal_node_child_slot(void *node, uint32_t child_num)
{
    uint32_t num_keys = *internal_node_num_keys(node);

    if (child_num > num_keys) {
        printf("Tried to access child_num %" PRIu32 " > num_keys %" PRIu32 "\n",
               child_num, num_keys);
        exit(EXIT_FAILURE);
    }
    if (child_num == num_keys) {
        return internal_node_right_child(node);
    }
    return internal_node_cell(node, child_num);
}

/* Page number of a child that must exist. Use this for reads. */
static uint32_t internal_node_child_page(void *node, uint32_t child_num)
{
    uint32_t page_num = *internal_node_child_slot(node, child_num);

    if (page_num == INVALID_PAGE_NUM) {
        printf("Tried to access child %" PRIu32
               " of node, but was invalid page\n",
               child_num);
        exit(EXIT_FAILURE);
    }
    return page_num;
}

static void initialize_internal_node(void *node)
{
    set_node_type(node, NODE_INTERNAL);
    set_node_root(node, false);
    *internal_node_num_keys(node) = 0;
    /*
     * Must be set explicitly: page 0 is the root, so a stray 0 here would
     * make this node the parent of the root.
     */
    *internal_node_right_child(node) = INVALID_PAGE_NUM;
}

/*
 * Index of the child that may contain `key`. Each key is the maximum of the
 * child on its left, so pick the first key >= `key`, or the right child.
 */
static uint32_t internal_node_find_child(void *node, uint32_t key)
{
    uint32_t low = 0;
    uint32_t high = *internal_node_num_keys(node);

    while (low != high) {
        uint32_t mid = (low + high) / 2;
        if (*internal_node_key(node, mid) >= key) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return low;
}

/* ------------------------------------------------------------------------
 * Search
 * ------------------------------------------------------------------------ */

/* Binary search over the sorted cells: the match, or the insertion point. */
static uint32_t leaf_search_index(void *node, uint32_t key)
{
    uint32_t low = 0;
    uint32_t high = *leaf_node_num_cells(node);

    while (low != high) {
        uint32_t mid = (low + high) / 2;
        uint32_t key_at_mid = *leaf_node_key(node, mid);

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
    uint32_t num_cells = *leaf_node_num_cells(node);
    uint32_t cell_num = leaf_search_index(node, key);

    Cursor *cursor = new_cursor(table, page_num);
    cursor->cell_num = cell_num;
    cursor->end_of_table = (cell_num >= num_cells);
    return cursor;
}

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

/* ------------------------------------------------------------------------
 * Keys and parent links
 * ------------------------------------------------------------------------ */

/*
 * An internal node's key is the maximum of the subtree to its left, which may
 * be deep, so for internal nodes follow right children down to a leaf.
 */
static uint32_t get_node_max_key(Pager *pager, void *node)
{
    if (get_node_type(node) == NODE_LEAF) {
        return *leaf_node_key(node, *leaf_node_num_cells(node) - 1);
    }
    void *right_child = pager_get_page(pager, *internal_node_right_child(node));
    return get_node_max_key(pager, right_child);
}

static void set_parent(Pager *pager, uint32_t child_page, uint32_t parent_page)
{
    *node_parent(pager_get_page(pager, child_page)) = parent_page;
}

/*
 * The child does not know its own page number, but its maximum key can be
 * found in the parent, so use that to locate the cell to update.
 */
static void update_internal_node_key(void *node, uint32_t old_key,
                                     uint32_t new_key)
{
    *internal_node_key(node, internal_node_find_child(node, old_key)) = new_key;
}

/* ------------------------------------------------------------------------
 * Root creation
 * ------------------------------------------------------------------------ */

/* Re-point the children of an internal node at `new_parent_page`. */
static void adopt_children(Table *table, void *node, uint32_t new_parent_page)
{
    uint32_t num_keys = *internal_node_num_keys(node);

    for (uint32_t i = 0; i < num_keys; i++) {
        set_parent(table->pager, internal_node_child_page(node, i),
                   new_parent_page);
    }
    set_parent(table->pager, *internal_node_right_child(node),
               new_parent_page);
}

/*
 * The root page is kept at page 0. Its current contents move to a new left
 * child, and the root becomes an internal node with two children.
 */
static void create_new_root(Table *table, uint32_t right_child_page_num)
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
    *internal_node_num_keys(root) = 1;
    *internal_node_child_slot(root, 0) = left_child_page_num;
    *internal_node_key(root, 0) = get_node_max_key(pager, left_child);
    *internal_node_right_child(root) = right_child_page_num;
    *node_parent(left_child) = table->root_page_num;
    *node_parent(right_child) = table->root_page_num;
}

/* ------------------------------------------------------------------------
 * Internal node insertion and splitting
 * ------------------------------------------------------------------------ */

/* The new child is above every key: the old right child becomes a cell. */
static void internal_node_append_rightmost(Table *table, void *parent,
                                           uint32_t old_right_page,
                                           uint32_t new_right_page)
{
    uint32_t num_keys = *internal_node_num_keys(parent);
    void *old_right = pager_get_page(table->pager, old_right_page);

    *internal_node_num_keys(parent) = num_keys + 1;
    *internal_node_child_slot(parent, num_keys) = old_right_page;
    *internal_node_key(parent, num_keys) =
        get_node_max_key(table->pager, old_right);
    *internal_node_right_child(parent) = new_right_page;
}

/* Shift cells from `index` onwards one slot right, then write the new cell. */
static void internal_node_insert_cell(void *parent, uint32_t index,
                                      uint32_t child_page,
                                      uint32_t child_max_key)
{
    uint32_t num_keys = *internal_node_num_keys(parent);

    for (uint32_t i = num_keys; i > index; i--) {
        memcpy(internal_node_cell(parent, i), internal_node_cell(parent, i - 1),
               INTERNAL_NODE_CELL_SIZE);
    }
    *internal_node_num_keys(parent) = num_keys + 1;
    *internal_node_cell(parent, index) = child_page;
    *internal_node_key(parent, index) = child_max_key;
}

static void internal_node_split_and_insert(Table *table,
                                           uint32_t parent_page_num,
                                           uint32_t child_page_num);

/* Add a child/key pair to the parent for the given child page. */
static void internal_node_insert(Table *table, uint32_t parent_page_num,
                                 uint32_t child_page_num)
{
    Pager *pager = table->pager;
    void *parent = pager_get_page(pager, parent_page_num);
    void *child = pager_get_page(pager, child_page_num);
    uint32_t child_max_key = get_node_max_key(pager, child);
    uint32_t right_page = *internal_node_right_child(parent);

    if (*internal_node_num_keys(parent) >= INTERNAL_NODE_MAX_CELLS) {
        internal_node_split_and_insert(table, parent_page_num, child_page_num);
        return;
    }

    *node_parent(child) = parent_page_num;

    if (right_page == INVALID_PAGE_NUM) {
        *internal_node_right_child(parent) = child_page_num;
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

/* Move the right child and the keys above the middle into the sibling. */
static void internal_node_move_upper_half(Table *table, void *node,
                                          uint32_t sibling_page)
{
    uint32_t *num_keys = internal_node_num_keys(node);

    internal_node_insert(table, sibling_page, *internal_node_right_child(node));
    *internal_node_right_child(node) = INVALID_PAGE_NUM;

    for (uint32_t i = INTERNAL_NODE_MAX_CELLS - 1;
         i > INTERNAL_NODE_MAX_CELLS / 2; i--) {
        internal_node_insert(table, sibling_page,
                             internal_node_child_page(node, i));
        (*num_keys)--;
    }
}

/*
 * After the upper half has moved, the child just before the middle key becomes
 * the right child. The middle key itself is dropped.
 */
static void internal_node_promote_middle_child(void *node)
{
    uint32_t *num_keys = internal_node_num_keys(node);

    *internal_node_right_child(node) =
        internal_node_child_page(node, *num_keys - 1);
    (*num_keys)--;
}

/*
 * Split a full internal node. The old node keeps the lower keys, a new
 * sibling takes the upper ones, and the pending child goes to whichever half
 * covers its key. The node's key in its parent is refreshed and the sibling
 * is inserted into the parent, which may split in turn.
 */
/* The pages taking part in one internal node split. */
typedef struct {
    uint32_t left_page;    /* node keeping the lower keys */
    uint32_t sibling_page; /* new node taking the upper keys */
    uint32_t parent_page;  /* node holding the left node's key */
    bool splitting_root;
} InternalSplit;

/*
 * Splitting the root moves its contents into a new left child, so the node
 * to split is that child, and its parent is the root itself.
 */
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
        split.parent_page = *node_parent(node);
        initialize_internal_node(pager_get_page(pager, split.sibling_page));
    }
    return split;
}

/*
 * Refresh the left node's key in its parent. A non-root sibling is then
 * inserted into the parent, which may split in turn.
 */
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

/*
 * Split a full internal node. The lower keys stay put, the upper ones move to
 * a new sibling, and the pending child goes to whichever half covers its key.
 */
static void internal_node_split_and_insert(Table *table,
                                           uint32_t node_page,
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

/* ------------------------------------------------------------------------
 * Leaf node insertion and splitting
 * ------------------------------------------------------------------------ */

static void leaf_write_cell(void *node, uint32_t cell_num, uint32_t key,
                            Row *value)
{
    *leaf_node_key(node, cell_num) = key;
    serialize_row(value, leaf_node_value(node, cell_num));
}

/*
 * Fill the two halves of a split. The final layout is walked from the right so
 * that no cell is overwritten before it has been moved. Slot i holds the new
 * cell at `split_at`, old cell i-1 above it, and old cell i below it.
 */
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
    uint32_t parent_page = *node_parent(old_node);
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
    *node_parent(new_node) = *node_parent(old_node);
    *leaf_node_next_leaf(new_node) = *leaf_node_next_leaf(old_node);
    *leaf_node_next_leaf(old_node) = new_page;

    leaf_distribute_cells(old_node, new_node, (int32_t)cursor->cell_num, key,
                          value);
    *leaf_node_num_cells(old_node) = LEAF_NODE_LEFT_SPLIT_COUNT;
    *leaf_node_num_cells(new_node) = LEAF_NODE_RIGHT_SPLIT_COUNT;

    if (is_node_root(old_node)) {
        create_new_root(table, new_page);
    } else {
        leaf_split_update_parent(table, old_node, old_max, new_page);
    }
}

/* Make room at `cell_num` by shifting later cells one slot right. */
static void leaf_shift_cells_right(void *node, uint32_t cell_num)
{
    for (uint32_t i = *leaf_node_num_cells(node); i > cell_num; i--) {
        memcpy(leaf_node_cell(node, i), leaf_node_cell(node, i - 1),
               LEAF_NODE_CELL_SIZE);
    }
}

void leaf_node_insert(Cursor *cursor, uint32_t key, Row *value)
{
    void *node = pager_get_page(cursor->table->pager, cursor->page_num);

    if (*leaf_node_num_cells(node) >= LEAF_NODE_MAX_CELLS) {
        leaf_node_split_and_insert(cursor, key, value);
        return;
    }

    leaf_shift_cells_right(node, cursor->cell_num);
    *leaf_node_num_cells(node) += 1;
    leaf_write_cell(node, cursor->cell_num, key, value);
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

/* ------------------------------------------------------------------------
 * Debug output
 * ------------------------------------------------------------------------ */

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
    uint32_t num_keys = *leaf_node_num_cells(node);

    indent(level);
    printf("- leaf (size %" PRIu32 ")\n", num_keys);
    for (uint32_t i = 0; i < num_keys; i++) {
        indent(level + 1);
        printf("- %" PRIu32 "\n", *leaf_node_key(node, i));
    }
}

static void print_internal(Pager *pager, void *node, uint32_t level)
{
    uint32_t num_keys = *internal_node_num_keys(node);

    indent(level);
    printf("- internal (size %" PRIu32 ")\n", num_keys);
    if (num_keys == 0) {
        return;
    }
    for (uint32_t i = 0; i < num_keys; i++) {
        print_tree(pager, internal_node_child_page(node, i), level + 1);
        indent(level + 1);
        printf("- key %" PRIu32 "\n", *internal_node_key(node, i));
    }
    print_tree(pager, *internal_node_right_child(node), level + 1);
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
