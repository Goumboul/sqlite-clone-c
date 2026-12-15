#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pgwire/buffer.h"

#define PG_BUFFER_MIN_CAPACITY 64

void pg_buffer_init(PgBuffer *buffer)
{
    buffer->data = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
}

void pg_buffer_free(PgBuffer *buffer)
{
    free(buffer->data);
    pg_buffer_init(buffer);
}

void pg_buffer_clear(PgBuffer *buffer)
{
    buffer->length = 0;
}

void pg_buffer_reserve(PgBuffer *buffer, size_t extra)
{
    size_t needed = buffer->length + extra;
    size_t capacity = buffer->capacity;
    unsigned char *data;

    if (needed <= capacity) {
        return;
    }
    if (capacity < PG_BUFFER_MIN_CAPACITY) {
        capacity = PG_BUFFER_MIN_CAPACITY;
    }
    while (capacity < needed) {
        capacity *= 2;
    }
    data = realloc(buffer->data, capacity);
    if (data == NULL) {
        perror("realloc");
        exit(EXIT_FAILURE);
    }
    buffer->data = data;
    buffer->capacity = capacity;
}

void pg_put_bytes(PgBuffer *buffer, const void *data, size_t length)
{
    if (length == 0) {
        return;
    }
    pg_buffer_reserve(buffer, length);
    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
}

void pg_put_char(PgBuffer *buffer, char value)
{
    pg_put_bytes(buffer, &value, 1);
}

void pg_put_int16(PgBuffer *buffer, uint16_t value)
{
    uint16_t network = htons(value);

    pg_put_bytes(buffer, &network, sizeof(network));
}

void pg_put_int32(PgBuffer *buffer, uint32_t value)
{
    uint32_t network = htonl(value);

    pg_put_bytes(buffer, &network, sizeof(network));
}

void pg_put_cstring(PgBuffer *buffer, const char *text)
{
    pg_put_bytes(buffer, text, strlen(text) + 1);
}

uint32_t pg_read_int32(const unsigned char *data)
{
    uint32_t network;

    memcpy(&network, data, sizeof(network));
    return ntohl(network);
}
