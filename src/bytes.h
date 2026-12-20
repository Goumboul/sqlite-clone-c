#ifndef BYTES_H
#define BYTES_H

#include <stddef.h>
#include <stdint.h>

/*
 * Integers in the database file are little-endian, whatever the machine's
 * byte order. They are encoded and decoded one byte at a time with shifts, so
 * the result does not depend on the host and no unaligned pointer is used.
 *
 * Each byte is converted to uint32_t before it is shifted. Otherwise a byte
 * >= 0x80 would be promoted to int and shifted into its sign bit, which is
 * undefined behaviour.
 */
static inline uint32_t read_u32(const void *base, size_t offset)
{
    const unsigned char *p = (const unsigned char *)base + offset;

    return (uint32_t)p[0]
           | ((uint32_t)p[1] << 8)
           | ((uint32_t)p[2] << 16)
           | ((uint32_t)p[3] << 24);
}

static inline void write_u32(void *base, size_t offset, uint32_t value)
{
    unsigned char *p = (unsigned char *)base + offset;

    p[0] = (unsigned char)(value & 0xffu);
    p[1] = (unsigned char)((value >> 8) & 0xffu);
    p[2] = (unsigned char)((value >> 16) & 0xffu);
    p[3] = (unsigned char)((value >> 24) & 0xffu);
}

#endif
