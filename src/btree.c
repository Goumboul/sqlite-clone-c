#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btree.h"

uint32_t *leaf_node_num_cells(void *node)
{
    return (uint32_t *)((char *)node + LEAF_NODE_NUM_CELLS_OFFSET);
}

uint32_t *leaf_node_next_leaf(void *node)
{
    return (uint32_t *)((char *)node + LEAF_NODE_NEXT_LEAF_OFFSET);
}

void *leaf_node_cell(void *node, uint32_t cell_num)
{
    return (char *)node + LEAF_NODE_HEADER_SIZE
           + cell_num * LEAF_NODE_CELL_SIZE;
}

uint32_t *leaf_node_key(void *node, uint32_t cell_num)
{
    return leaf_node_cell(node, cell_num);
}

void *leaf_node_value(void *node, uint32_t cell_num)
{
    return (char *)leaf_node_cell(node, cell_num) + LEAF_NODE_KEY_SIZE;
}

static uint32_t *internal_node_num_keys(void *node)
{
    return (uint32_t *)((char *)node + INTERNAL_NODE_NUM_KEYS_OFFSET);
}

static uint32_t *internal_node_right_child(void *node)
{
    return (uint32_t *)((char *)node + INTERNAL_NODE_RIGHT_CHILD_OFFSET);
}

static uint32_t *internal_node_cell(void *node, uint32_t cell_num)
{
    return (uint32_t *)((char *)node + INTERNAL_NODE_HEADER_SIZE
                        + cell_num * INTERNAL_NODE_CELL_SIZE);
}

static uint32_t *internal_node_child(void *node, uint32_t child_num)
{
    uint32_t num_keys = *internal_node_num_keys(node);

    if (child_num > num_keys) {
        printf("Tried to access child_num %" PRIu32 " > num_keys %" PRIu32 "\n",
               child_num, num_keys);
        exit(EXIT_FAILURE);
    }

    uint32_t *child;
    if (child_num == num_keys) {
        child = internal_node_right_child(node);
    } else {
        child = internal_node_cell(node, child_num);
    }
    if (*child == INVALID_PAGE_NUM) {
        printf("Tried to access child %" PRIu32 " of node, but was invalid page\n",
               child_num);
        exit(EXIT_FAILURE);
    }
    return child;
}

static uint32_t *internal_node_key(void *node, uint32_t key_num)
{
    return (uint32_t *)((char *)internal_node_cell(node, key_num)
                        + INTERNAL_NODE_CHILD_SIZE);
}

NodeType get_node_type(void *node)
{
    uint8_t value = *((uint8_t *)((char *)node + NODE_TYPE_OFFSET));
    return (NodeType)value;
}

void set_node_type(void *node, NodeType type)
{
    uint8_t value = type;
    *((uint8_t *)((char *)node + NODE_TYPE_OFFSET)) = value;
}

static bool is_node_root(void *node)
{
    uint8_t value = *((uint8_t *)((char *)node + IS_ROOT_OFFSET));
    return (bool)value;
}

void set_node_root(void *node, bool is_root)
{
    uint8_t value = is_root;
    *((uint8_t *)((char *)node + IS_ROOT_OFFSET)) = value;
}

void initialize_leaf_node(void *node)
{
    set_node_type(node, NODE_LEAF);
    set_node_root(node, false);
    *leaf_node_num_cells(node) = 0;
    *leaf_node_next_leaf(node) = 0; /* 0 means no sibling */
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
 * Return the position of the key in the leaf. If the key is not present,
 * return the position where it should be inserted.
 */
Cursor *leaf_node_find(Table *table, uint32_t page_num, uint32_t key)
{
    void *node = pager_get_page(table->pager, page_num);
    uint32_t num_cells = *leaf_node_num_cells(node);

    Cursor *cursor = malloc(sizeof(Cursor));
    if (cursor == NULL) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    cursor->table = table;
    cursor->page_num = page_num;

    /* Binary search over the cells, which are kept sorted by key. */
    uint32_t min_index = 0;
    uint32_t one_past_max_index = num_cells;
    while (one_past_max_index != min_index) {
        uint32_t index = (min_index + one_past_max_index) / 2;
        uint32_t key_at_index = *leaf_node_key(node, index);
        if (key == key_at_index) {
            min_index = index;
            break;
        }
        if (key < key_at_index) {
            one_past_max_index = index;
        } else {
            min_index = index + 1;
        }
    }

    cursor->cell_num = min_index;
    cursor->end_of_table = (min_index >= num_cells);
    return cursor;
}

/*
 * Return the index of the child that may contain the key. Internal node keys
 * are the maximum key of the child on their left, so we look for the first
 * key that is >= the searched key (or the right child if there is none).
 */
static uint32_t internal_node_find_child(void *node, uint32_t key)
{
    uint32_t min_index = 0;
    uint32_t max_index = *internal_node_num_keys(node);

    while (min_index != max_index) {
        uint32_t index = (min_index + max_index) / 2;
        uint32_t key_to_right = *internal_node_key(node, index);
        if (key_to_right >= key) {
            max_index = index;
        } else {
            min_index = index + 1;
        }
    }
    return min_index;
}

Cursor *node_find(Table *table, uint32_t page_num, uint32_t key)
{
    void *node = pager_get_page(table->pager, page_num);

    if (get_node_type(node) == NODE_LEAF) {
        return leaf_node_find(table, page_num, key);
    }

    uint32_t child_index = internal_node_find_child(node, key);
    uint32_t child_num = *internal_node_child(node, child_index);
    return node_find(table, child_num, key);
}

static uint32_t get_unused_page_num(Pager *pager)
{
    /* Pages are only appended for now, so the next free page is num_pages. */
    return pager->num_pages;
}

static uint32_t *node_parent(void *node)
{
    return (uint32_t *)((char *)node + PARENT_POINTER_OFFSET);
}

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

static void internal_node_split_and_insert(Table *table,
                                           uint32_t parent_page_num,
                                           uint32_t child_page_num);

/*
 * The root page is kept at page 0. Its current contents move to a new left
 * child, and the root becomes an internal node with two children.
 */
static void create_new_root(Table *table, uint32_t right_child_page_num)
{
    void *root = pager_get_page(table->pager, table->root_page_num);
    void *right_child = pager_get_page(table->pager, right_child_page_num);
    uint32_t left_child_page_num = get_unused_page_num(table->pager);
    void *left_child = pager_get_page(table->pager, left_child_page_num);

    /*
     * If the old root was internal, the new children must be internal too,
     * and their children must be re-pointed at the new left child.
     */
    if (get_node_type(root) == NODE_INTERNAL) {
        initialize_internal_node(right_child);
        initialize_internal_node(left_child);
    }

    memcpy(left_child, root, PAGE_SIZE);
    set_node_root(left_child, false);

    if (get_node_type(left_child) == NODE_INTERNAL) {
        for (uint32_t i = 0; i < *internal_node_num_keys(left_child); i++) {
            void *child = pager_get_page(table->pager,
                                         *internal_node_child(left_child, i));
            *node_parent(child) = left_child_page_num;
        }
        void *child = pager_get_page(table->pager,
                                     *internal_node_right_child(left_child));
        *node_parent(child) = left_child_page_num;
    }

    initialize_internal_node(root);
    set_node_root(root, true);
    *internal_node_num_keys(root) = 1;
    *internal_node_child(root, 0) = left_child_page_num;
    *internal_node_key(root, 0) = get_node_max_key(table->pager, left_child);
    *internal_node_right_child(root) = right_child_page_num;
    *node_parent(left_child) = table->root_page_num;
    *node_parent(right_child) = table->root_page_num;
}

/*
 * The child does not know its own page number, but its maximum key can be
 * found in the parent, so use that to locate the cell to update.
 */
static void update_internal_node_key(void *node, uint32_t old_key,
                                     uint32_t new_key)
{
    uint32_t old_child_index = internal_node_find_child(node, old_key);
    *internal_node_key(node, old_child_index) = new_key;
}

/* Add a child/key pair to the parent for the given child page. */
static void internal_node_insert(Table *table, uint32_t parent_page_num,
                                 uint32_t child_page_num)
{
    void *parent = pager_get_page(table->pager, parent_page_num);
    void *child = pager_get_page(table->pager, child_page_num);
    uint32_t child_max_key = get_node_max_key(table->pager, child);
    uint32_t index = internal_node_find_child(parent, child_max_key);

    uint32_t original_num_keys = *internal_node_num_keys(parent);

    if (original_num_keys >= INTERNAL_NODE_MAX_CELLS) {
        /*
         * Split before incrementing the key count: otherwise the parent
         * would briefly hold a key that was never written.
         */
        internal_node_split_and_insert(table, parent_page_num, child_page_num);
        return;
    }

    uint32_t right_child_page_num = *internal_node_right_child(parent);
    /* An empty internal node takes the child as its right child. */
    if (right_child_page_num == INVALID_PAGE_NUM) {
        *internal_node_right_child(parent) = child_page_num;
        return;
    }

    void *right_child = pager_get_page(table->pager, right_child_page_num);
    *internal_node_num_keys(parent) = original_num_keys + 1;

    if (child_max_key > get_node_max_key(table->pager, right_child)) {
        /* The new child becomes the rightmost one; demote the old right child. */
        *internal_node_child(parent, original_num_keys) = right_child_page_num;
        *internal_node_key(parent, original_num_keys) =
            get_node_max_key(table->pager, right_child);
        *internal_node_right_child(parent) = child_page_num;
    } else {
        /* Make room for the new cell, then write it at index. */
        for (uint32_t i = original_num_keys; i > index; i--) {
            memcpy(internal_node_cell(parent, i),
                   internal_node_cell(parent, i - 1), INTERNAL_NODE_CELL_SIZE);
        }
        *internal_node_child(parent, index) = child_page_num;
        *internal_node_key(parent, index) = child_max_key;
    }
}

/*
 * Split a full internal node. The old node keeps the lower keys, a new
 * sibling takes the upper ones, the middle key is dropped (its child becomes
 * the old node's right child), and the child being inserted goes to whichever
 * half it belongs in.
 */
static void internal_node_split_and_insert(Table *table,
                                           uint32_t parent_page_num,
                                           uint32_t child_page_num)
{
    uint32_t old_page_num = parent_page_num;
    void *old_node = pager_get_page(table->pager, parent_page_num);
    uint32_t old_max = get_node_max_key(table->pager, old_node);

    void *child = pager_get_page(table->pager, child_page_num);
    uint32_t child_max = get_node_max_key(table->pager, child);

    uint32_t new_page_num = get_unused_page_num(table->pager);

    /*
     * If the old node is the root, the new root (created below) will hold
     * the new sibling. Otherwise the sibling is inserted into the existing
     * parent once the keys have been moved.
     */
    uint32_t splitting_root = is_node_root(old_node);

    void *parent;
    void *new_node;
    if (splitting_root) {
        create_new_root(table, new_page_num);
        parent = pager_get_page(table->pager, table->root_page_num);
        /* The old contents now live in the new root's left child. */
        old_page_num = *internal_node_child(parent, 0);
        old_node = pager_get_page(table->pager, old_page_num);
    } else {
        parent = pager_get_page(table->pager, *node_parent(old_node));
        new_node = pager_get_page(table->pager, new_page_num);
        initialize_internal_node(new_node);
    }

    uint32_t *old_num_keys = internal_node_num_keys(old_node);

    /* Move the right child first, leaving the old node's right child empty. */
    uint32_t cur_page_num = *internal_node_right_child(old_node);
    void *cur = pager_get_page(table->pager, cur_page_num);

    internal_node_insert(table, new_page_num, cur_page_num);
    *node_parent(cur) = new_page_num;
    *internal_node_right_child(old_node) = INVALID_PAGE_NUM;

    /* Move the upper keys (above the middle) into the new node. */
    for (uint32_t i = INTERNAL_NODE_MAX_CELLS - 1;
         i > INTERNAL_NODE_MAX_CELLS / 2; i--) {
        cur_page_num = *internal_node_child(old_node, i);
        cur = pager_get_page(table->pager, cur_page_num);

        internal_node_insert(table, new_page_num, cur_page_num);
        *node_parent(cur) = new_page_num;

        (*old_num_keys)--;
    }

    /* The child just before the middle key becomes the old node's right child. */
    *internal_node_right_child(old_node) =
        *internal_node_child(old_node, *old_num_keys - 1);
    (*old_num_keys)--;

    /* Insert the pending child into whichever half covers its key. */
    uint32_t max_after_split = get_node_max_key(table->pager, old_node);
    uint32_t destination_page_num =
        child_max < max_after_split ? old_page_num : new_page_num;

    internal_node_insert(table, destination_page_num, child_page_num);
    *node_parent(child) = destination_page_num;

    update_internal_node_key(parent, old_max,
                             get_node_max_key(table->pager, old_node));

    if (!splitting_root) {
        internal_node_insert(table, *node_parent(old_node), new_page_num);
        *node_parent(new_node) = *node_parent(old_node);
    }
}

static void leaf_node_split_and_insert(Cursor *cursor, uint32_t key,
                                       Row *value)
{
    void *old_node = pager_get_page(cursor->table->pager, cursor->page_num);
    uint32_t old_max = get_node_max_key(cursor->table->pager, old_node);
    uint32_t new_page_num = get_unused_page_num(cursor->table->pager);
    void *new_node = pager_get_page(cursor->table->pager, new_page_num);
    initialize_leaf_node(new_node);
    *node_parent(new_node) = *node_parent(old_node);

    /* Link the new leaf into the sibling chain right after the old one. */
    *leaf_node_next_leaf(new_node) = *leaf_node_next_leaf(old_node);
    *leaf_node_next_leaf(old_node) = new_page_num;

    /*
     * Distribute the existing cells and the new one between the two nodes.
     * Walk from the right so that no cell is overwritten before it is moved.
     */
    for (int32_t i = LEAF_NODE_MAX_CELLS; i >= 0; i--) {
        void *destination_node = (i >= (int32_t)LEAF_NODE_LEFT_SPLIT_COUNT)
                                     ? new_node
                                     : old_node;
        uint32_t index_within_node = i % LEAF_NODE_LEFT_SPLIT_COUNT;

        if (i == (int32_t)cursor->cell_num) {
            *leaf_node_key(destination_node, index_within_node) = key;
            serialize_row(value,
                          leaf_node_value(destination_node, index_within_node));
        } else if (i > (int32_t)cursor->cell_num) {
            memcpy(leaf_node_cell(destination_node, index_within_node),
                   leaf_node_cell(old_node, i - 1), LEAF_NODE_CELL_SIZE);
        } else {
            memcpy(leaf_node_cell(destination_node, index_within_node),
                   leaf_node_cell(old_node, i), LEAF_NODE_CELL_SIZE);
        }
    }

    *leaf_node_num_cells(old_node) = LEAF_NODE_LEFT_SPLIT_COUNT;
    *leaf_node_num_cells(new_node) = LEAF_NODE_RIGHT_SPLIT_COUNT;

    if (is_node_root(old_node)) {
        create_new_root(cursor->table, new_page_num);
    } else {
        uint32_t parent_page_num = *node_parent(old_node);
        uint32_t new_max = get_node_max_key(cursor->table->pager, old_node);
        void *parent = pager_get_page(cursor->table->pager, parent_page_num);

        update_internal_node_key(parent, old_max, new_max);
        internal_node_insert(cursor->table, parent_page_num, new_page_num);
    }
}

/*
 * Worst-case number of pages a leaf split can allocate: the new leaf, one new
 * sibling per internal level on the insert path, and the new left child when
 * the root itself has to split.
 */
uint32_t btree_insert_page_budget(Table *table)
{
    uint32_t internal_levels = 0;
    void *node = pager_get_page(table->pager, table->root_page_num);

    while (get_node_type(node) == NODE_INTERNAL) {
        internal_levels++;
        node = pager_get_page(table->pager, *internal_node_child(node, 0));
    }
    return internal_levels + 2;
}

void leaf_node_insert(Cursor *cursor, uint32_t key, Row *value)
{
    void *node = pager_get_page(cursor->table->pager, cursor->page_num);
    uint32_t num_cells = *leaf_node_num_cells(node);

    if (num_cells >= LEAF_NODE_MAX_CELLS) {
        leaf_node_split_and_insert(cursor, key, value);
        return;
    }

    if (cursor->cell_num < num_cells) {
        /* Make room for the new cell. */
        for (uint32_t i = num_cells; i > cursor->cell_num; i--) {
            memcpy(leaf_node_cell(node, i), leaf_node_cell(node, i - 1),
                   LEAF_NODE_CELL_SIZE);
        }
    }

    *leaf_node_num_cells(node) += 1;
    *leaf_node_key(node, cursor->cell_num) = key;
    serialize_row(value, leaf_node_value(node, cursor->cell_num));
}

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

void print_tree(Pager *pager, uint32_t page_num, uint32_t indentation_level)
{
    void *node = pager_get_page(pager, page_num);
    uint32_t num_keys;
    uint32_t child;

    switch (get_node_type(node)) {
    case NODE_LEAF:
        num_keys = *leaf_node_num_cells(node);
        indent(indentation_level);
        printf("- leaf (size %" PRIu32 ")\n", num_keys);
        for (uint32_t i = 0; i < num_keys; i++) {
            indent(indentation_level + 1);
            printf("- %" PRIu32 "\n", *leaf_node_key(node, i));
        }
        break;
    case NODE_INTERNAL:
        num_keys = *internal_node_num_keys(node);
        indent(indentation_level);
        printf("- internal (size %" PRIu32 ")\n", num_keys);
        if (num_keys > 0) {
            for (uint32_t i = 0; i < num_keys; i++) {
                child = *internal_node_child(node, i);
                print_tree(pager, child, indentation_level + 1);

                indent(indentation_level + 1);
                printf("- key %" PRIu32 "\n", *internal_node_key(node, i));
            }
            child = *internal_node_right_child(node);
            print_tree(pager, child, indentation_level + 1);
        }
        break;
    }
}
