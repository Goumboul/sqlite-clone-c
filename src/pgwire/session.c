#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "pgwire/buffer.h"
#include "pgwire/message.h"
#include "pgwire/session.h"
#include "pgwire/startup_message.h"

#define PG_PROTOCOL_VERSION_3_0 196608
#define PG_SSL_REQUEST_CODE 80877103
#define PG_GSSENC_REQUEST_CODE 80877104
#define PG_CANCEL_REQUEST_CODE 80877102
#define PG_SERVER_VERSION "14.0 (sqlite-clone-c)"
#define PG_SQLSTATE_NOT_IMPLEMENTED "0A000"
#define PG_SQLSTATE_PROTOCOL_VIOLATION "08P01"
#define PG_SQLSTATE_INVALID_AUTHORIZATION "28000"
#define PG_MESSAGE_TERMINATE 'X'

typedef enum {
    STARTUP_READY,
    STARTUP_CLOSE
} StartupOutcome;

static void put_error_field(PgBuffer *body, char code, const char *value)
{
    pg_put_char(body, code);
    pg_put_cstring(body, value);
}

static bool send_error(int fd, const char *sqlstate, const char *message)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    put_error_field(&body, 'S', "ERROR");
    put_error_field(&body, 'V', "ERROR");
    put_error_field(&body, 'C', sqlstate);
    put_error_field(&body, 'M', message);
    pg_put_char(&body, '\0');
    sent = pg_send_message(fd, 'E', &body);
    pg_buffer_free(&body);
    return sent;
}

static bool send_auth_ok(int fd)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    pg_put_int32(&body, 0);
    sent = pg_send_message(fd, 'R', &body);
    pg_buffer_free(&body);
    return sent;
}

static bool send_parameter_status(int fd, const char *name, const char *value)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    pg_put_cstring(&body, name);
    pg_put_cstring(&body, value);
    sent = pg_send_message(fd, 'S', &body);
    pg_buffer_free(&body);
    return sent;
}

static bool send_ready_for_query(int fd)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    pg_put_char(&body, 'I');
    sent = pg_send_message(fd, 'Z', &body);
    pg_buffer_free(&body);
    return sent;
}

static StartupOutcome read_startup_params(int fd, const PgBuffer *body,
                                          StartupParams *params)
{
    size_t parameters_length = body->length - sizeof(uint32_t);
    StartupParseStatus status = parse_startup_params(
        body->data + sizeof(uint32_t), parameters_length, params);

    if (status == STARTUP_PARAMS_MISSING_USER) {
        send_error(fd, PG_SQLSTATE_INVALID_AUTHORIZATION,
                   "no PostgreSQL user name specified in startup packet");
        return STARTUP_CLOSE;
    }
    if (status == STARTUP_PARAMS_MALFORMED) {
        send_error(fd, PG_SQLSTATE_PROTOCOL_VIOLATION, "invalid startup message");
        return STARTUP_CLOSE;
    }
    fprintf(stderr, "user=%s database=%s\n", params->user, params->database);
    return STARTUP_READY;
}

static StartupOutcome negotiate_startup(int fd, PgBuffer *body, StartupParams *params)
{
    for (;;) {
        if (!pg_recv_startup(fd, body) || body->length < sizeof(uint32_t)) {
            return STARTUP_CLOSE;
        }

        uint32_t code = pg_read_int32(body->data);

        if (code == PG_SSL_REQUEST_CODE || code == PG_GSSENC_REQUEST_CODE) {
            if (!pg_send_raw(fd, "N", 1)) {
                return STARTUP_CLOSE;
            }
            continue;
        }
        if (code == PG_CANCEL_REQUEST_CODE) {
            return STARTUP_CLOSE;
        }
        if (code != PG_PROTOCOL_VERSION_3_0) {
            send_error(fd, PG_SQLSTATE_PROTOCOL_VIOLATION,
                       "unsupported frontend protocol version");
            return STARTUP_CLOSE;
        }
        return read_startup_params(fd, body, params);
    }
}

static bool send_handshake_reply(int fd)
{
    return send_auth_ok(fd)
           && send_parameter_status(fd, "server_version", PG_SERVER_VERSION)
           && send_parameter_status(fd, "client_encoding", "UTF8")
           && send_parameter_status(fd, "DateStyle", "ISO, MDY")
           && send_ready_for_query(fd);
}

static bool handshake(int fd, PgBuffer *body, StartupParams *params)
{
    if (negotiate_startup(fd, body, params) != STARTUP_READY) {
        return false;
    }
    return send_handshake_reply(fd);
}

static bool handle_message(int fd)
{
    return send_error(fd, PG_SQLSTATE_NOT_IMPLEMENTED,
                      "query execution is not implemented yet")
           && send_ready_for_query(fd);
}

void pg_handle_connection(int fd)
{
    PgBuffer body;
    StartupParams params;
    char type;

    pg_buffer_init(&body);
    if (handshake(fd, &body, &params)) {
        while (pg_recv_message(fd, &type, &body) && type != PG_MESSAGE_TERMINATE) {
            if (!handle_message(fd)) {
                break;
            }
        }
    }
    pg_buffer_free(&body);
}
