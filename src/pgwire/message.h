#ifndef PGWIRE_MESSAGE_H
#define PGWIRE_MESSAGE_H

#include <stdbool.h>
#include <stddef.h>

#include "pgwire/buffer.h"

#define PG_MAX_MESSAGE_SIZE (64 * 1024)

bool pg_recv_startup(int fd, PgBuffer *body);
bool pg_recv_message(int fd, char *type, PgBuffer *body);
bool pg_send_message(int fd, char type, const PgBuffer *body);
bool pg_send_raw(int fd, const void *data, size_t length);

#endif
