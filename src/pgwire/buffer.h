#ifndef PGWIRE_BUFFER_H
#define PGWIRE_BUFFER_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    unsigned char *data;
    size_t length;
    size_t capacity;
} PgBuffer;

void pg_buffer_init(PgBuffer *buffer);
void pg_buffer_free(PgBuffer *buffer);
void pg_buffer_clear(PgBuffer *buffer);
void pg_buffer_reserve(PgBuffer *buffer, size_t extra);
void pg_put_bytes(PgBuffer *buffer, const void *data, size_t length);
void pg_put_char(PgBuffer *buffer, char value);
void pg_put_int16(PgBuffer *buffer, uint16_t value);
void pg_put_int32(PgBuffer *buffer, uint32_t value);
void pg_put_cstring(PgBuffer *buffer, const char *text);
uint32_t pg_read_int32(const unsigned char *data);

#endif
