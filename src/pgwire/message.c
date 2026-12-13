#include <errno.h>
#include <sys/socket.h>

#include "pgwire/message.h"

#define PG_LENGTH_SIZE 4
#define PG_HEADER_SIZE 5

static bool recv_exact(int fd, void *data, size_t length)
{
    unsigned char *cursor = data;

    while (length > 0) {
        ssize_t received = recv(fd, cursor, length, 0);

        if (received <= 0) {
            return false;
        }
        cursor += received;
        length -= (size_t)received;
    }
    return true;
}

static bool recv_body(int fd, size_t length, PgBuffer *body)
{
    pg_buffer_clear(body);
    pg_buffer_reserve(body, length);
    if (!recv_exact(fd, body->data, length)) {
        return false;
    }
    body->length = length;
    return true;
}

bool pg_recv_startup(int fd, PgBuffer *body)
{
    unsigned char length_bytes[PG_LENGTH_SIZE];
    uint32_t length;

    if (!recv_exact(fd, length_bytes, sizeof(length_bytes))) {
        return false;
    }
    length = pg_read_int32(length_bytes);
    if (length < PG_LENGTH_SIZE * 2 || length > PG_MAX_MESSAGE_SIZE) {
        return false;
    }
    return recv_body(fd, length - PG_LENGTH_SIZE, body);
}

bool pg_recv_message(int fd, char *type, PgBuffer *body)
{
    unsigned char header[PG_HEADER_SIZE];
    uint32_t length;

    if (!recv_exact(fd, header, sizeof(header))) {
        return false;
    }
    length = pg_read_int32(header + 1);
    if (length < PG_LENGTH_SIZE || length - PG_LENGTH_SIZE > PG_MAX_MESSAGE_SIZE) {
        return false;
    }
    *type = (char)header[0];
    return recv_body(fd, length - PG_LENGTH_SIZE, body);
}

bool pg_send_raw(int fd, const void *data, size_t length)
{
    const unsigned char *cursor = data;

    while (length > 0) {
        ssize_t sent = send(fd, cursor, length, MSG_NOSIGNAL);

        if (sent == -1) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        cursor += sent;
        length -= (size_t)sent;
    }
    return true;
}

bool pg_send_message(int fd, char type, const PgBuffer *body)
{
    PgBuffer frame;
    bool sent;

    pg_buffer_init(&frame);
    pg_put_char(&frame, type);
    pg_put_int32(&frame, (uint32_t)(body->length + PG_LENGTH_SIZE));
    pg_put_bytes(&frame, body->data, body->length);
    sent = pg_send_raw(fd, frame.data, frame.length);
    pg_buffer_free(&frame);
    return sent;
}
