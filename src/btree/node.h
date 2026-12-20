#ifndef BTREE_NODE_H
#define BTREE_NODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "btree/layout.h"
#include "pager.h"

static inline void *node_at(void *node, size_t offset)
{
    return (char *)node + offset;
}

static inline uint8_t *node_u8(void *node, size_t offset)
{
    return node_at(node, offset);
}

/*
 * Node fields are stored at byte offsets that are not multiples of 4, so a
 * uint32_t cannot be read through a pointer cast (undefined behaviour). These
 * helpers copy the bytes with memcpy instead: the compiler turns each into a
 * single mov on x86. The byte order is the machine's, as before.
 */
static inline uint32_t read_u32(const void *base, size_t offset)
{
    uint32_t value;

    memcpy(&value, (const char *)base + offset, sizeof(value));
    return value;
}

static inline void write_u32(void *base, size_t offset, uint32_t value)
{
    memcpy((char *)base + offset, &value, sizeof(value));
}

NodeType get_node_type(void *node);
void set_node_type(void *node, NodeType type);
bool is_node_root(void *node);
void set_node_root(void *node, bool is_root);
uint32_t node_get_parent(void *node);
void node_set_parent(void *node, uint32_t parent_page);
uint32_t get_unused_page_num(Pager *pager);
uint32_t get_node_max_key(Pager *pager, void *node);

#endif
