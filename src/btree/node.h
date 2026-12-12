#ifndef BTREE_NODE_H
#define BTREE_NODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

static inline uint32_t *node_u32(void *node, size_t offset)
{
    return node_at(node, offset);
}

NodeType get_node_type(void *node);
void set_node_type(void *node, NodeType type);
bool is_node_root(void *node);
void set_node_root(void *node, bool is_root);
uint32_t *node_parent(void *node);
uint32_t get_unused_page_num(Pager *pager);
uint32_t get_node_max_key(Pager *pager, void *node);

#endif
