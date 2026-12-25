#include <ctype.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pgwire/buffer.h"
#include "pgwire/message.h"
#include "pgwire/session.h"
#include "pgwire/startup_message.h"
#include "query.h"
#include "repl.h"
#include "row.h"

#define PG_PROTOCOL_VERSION_3_0 196608
#define PG_SSL_REQUEST_CODE 80877103
#define PG_GSSENC_REQUEST_CODE 80877104
#define PG_CANCEL_REQUEST_CODE 80877102
#define PG_SERVER_VERSION "14.0 (sqlite-clone-c)"
#define PG_SQLSTATE_NOT_IMPLEMENTED "0A000"
#define PG_SQLSTATE_PROTOCOL_VIOLATION "08P01"
#define PG_SQLSTATE_INVALID_AUTHORIZATION "28000"
#define PG_MESSAGE_TERMINATE 'X'
#define PG_MESSAGE_QUERY 'Q'
#define PG_MESSAGE_SYNC 'S'
#define PG_OID_INT8 20
#define PG_OID_TEXT 25
#define PG_SQLSTATE_SYNTAX_ERROR "42601"
#define PG_SQLSTATE_STRING_TOO_LONG "22001"
#define PG_SQLSTATE_NUMERIC_OUT_OF_RANGE "22003"
#define PG_SQLSTATE_UNIQUE_VIOLATION "23505"
#define PG_SQLSTATE_PROGRAM_LIMIT "54000"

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

typedef struct {
    int fd;
    Table *table;
    /* Set after an extended-protocol error: ignore messages until Sync. */
    bool skipping;
} Session;

typedef struct {
    int fd;
    bool ok;
} SelectSink;

static void put_text_column(PgBuffer *body, const char *text)
{
    size_t length = strlen(text);

    pg_put_int32(body, (uint32_t)length);
    pg_put_bytes(body, text, length);
}

/* Sends one DataRow for `row` (id as text, every column in text format). */
static bool send_data_row(int fd, const Row *row)
{
    PgBuffer body;
    char id_text[11];
    bool sent;

    snprintf(id_text, sizeof(id_text), "%" PRIu32, row->id);

    pg_buffer_init(&body);
    pg_put_int16(&body, COLUMN_COUNT);
    put_text_column(&body, id_text);
    put_text_column(&body, row->username);
    put_text_column(&body, row->email);
    sent = pg_send_message(fd, 'D', &body);
    pg_buffer_free(&body);
    return sent;
}

static bool send_row_description(int fd)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    pg_put_int16(&body, COLUMN_COUNT);
    for (size_t i = 0; i < COLUMN_COUNT; i++) {
        bool is_id = (i == 0);

        pg_put_cstring(&body, COLUMNS[i].name);
        pg_put_int32(&body, 0);                 /* table OID */
        pg_put_int16(&body, 0);                 /* column attribute number */
        pg_put_int32(&body, is_id ? PG_OID_INT8 : PG_OID_TEXT);
        pg_put_int16(&body, is_id ? 8 : (uint16_t)-1);  /* type size, -1 = varlena */
        pg_put_int32(&body, (uint32_t)-1);      /* type modifier */
        pg_put_int16(&body, 0);                 /* text format */
    }
    sent = pg_send_message(fd, 'T', &body);
    pg_buffer_free(&body);
    return sent;
}

static bool send_command_complete(int fd, const char *tag)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    pg_put_cstring(&body, tag);
    sent = pg_send_message(fd, 'C', &body);
    pg_buffer_free(&body);
    return sent;
}

static bool send_empty_query(int fd)
{
    PgBuffer body;
    bool sent;

    pg_buffer_init(&body);
    sent = pg_send_message(fd, 'I', &body);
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

/* The body must be non-empty, end with NUL, and contain no earlier NUL. */
static bool is_query_text_valid(const PgBuffer *body)
{
    if (body->length == 0 || body->data[body->length - 1] != '\0') {
        return false;
    }
    return strlen((const char *)body->data) == body->length - 1;
}

/* Only whitespace and semicolons: the server answers EmptyQueryResponse. */
static bool is_empty_statement(const char *text)
{
    for (; *text != '\0'; text++) {
        if (!isspace((unsigned char)*text) && *text != ';') {
            return false;
        }
    }
    return true;
}

/* Copies the query text into a LineBuffer sized to the message. */
static LineBuffer *line_from_body(const PgBuffer *body)
{
    LineBuffer *line = line_buffer_create();

    line->buffer = malloc(body->length);
    if (line->buffer == NULL) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    memcpy(line->buffer, body->data, body->length);
    line->buffer_length = body->length;
    line->input_length = (ssize_t)body->length - 1;
    return line;
}

static bool send_compile_error(int fd, CompileStatus status)
{
    switch (status) {
    case COMPILE_STRING_TOO_LONG:
        return send_error(fd, PG_SQLSTATE_STRING_TOO_LONG,
                          "value too long for column");
    case COMPILE_NEGATIVE_ID:
    case COMPILE_ID_TOO_LARGE:
        return send_error(fd, PG_SQLSTATE_NUMERIC_OUT_OF_RANGE,
                          "id is out of range");
    default:
        return send_error(fd, PG_SQLSTATE_SYNTAX_ERROR, "syntax error");
    }
}

/* Streams the rows; a failed send is kept in sink->ok and stops further sends. */
static void on_select_row(Row *row, void *ctx)
{
    SelectSink *sink = ctx;

    if (sink->ok) {
        sink->ok = send_data_row(sink->fd, row);
    }
}

static bool run_select(int fd, Table *table, Query *query)
{
    SelectSink sink = {fd, true};
    ExecuteResult result;
    char tag[32];

    if (!send_row_description(fd)) {
        return false;
    }
    result = execute_query(query, table, on_select_row, &sink);
    if (!sink.ok) {
        return false;
    }
    snprintf(tag, sizeof(tag), "SELECT %" PRIu32, result.row_count);
    return send_command_complete(fd, tag);
}

static bool run_insert(int fd, Table *table, Query *query)
{
    ExecuteResult result = execute_query(query, table, NULL, NULL);

    if (result.status == EXECUTE_SUCCESS) {
        return send_command_complete(fd, "INSERT 0 1");
    }
    if (result.status == EXECUTE_DUPLICATE_KEY) {
        return send_error(fd, PG_SQLSTATE_UNIQUE_VIOLATION,
                          "duplicate key value violates unique constraint");
    }
    return send_error(fd, PG_SQLSTATE_PROGRAM_LIMIT, "table is full");
}

/* Runs one Query message. Returns false when the connection must close. */
static bool execute_simple_query(int fd, Table *table, const PgBuffer *body)
{
    LineBuffer *line;
    Query query;
    CompileStatus status;
    bool alive;

    if (!is_query_text_valid(body)) {
        return send_error(fd, PG_SQLSTATE_PROTOCOL_VIOLATION,
                          "invalid query message");
    }

    line = line_from_body(body);
    if (is_empty_statement(line->buffer)) {
        alive = send_empty_query(fd);
    } else {
        status = compile_query(line, &query);
        if (status != COMPILE_OK) {
            alive = send_compile_error(fd, status);
        } else if (query.kind == QUERY_PRAGMA) {
            alive = send_error(fd, PG_SQLSTATE_NOT_IMPLEMENTED,
                               "pragma is not supported over the wire");
        } else if (query.kind == QUERY_SELECT) {
            alive = run_select(fd, table, &query);
        } else {
            alive = run_insert(fd, table, &query);
        }
    }
    line_buffer_free(line);
    return alive;
}

static bool handle_message(Session *session, char type, const PgBuffer *body)
{
    if (type == PG_MESSAGE_SYNC) {
        session->skipping = false;
        return send_ready_for_query(session->fd);
    }
    if (session->skipping) {
        return true;
    }
    if (type == PG_MESSAGE_QUERY) {
        return execute_simple_query(session->fd, session->table, body)
               && send_ready_for_query(session->fd);
    }
    /* Any other message belongs to the extended protocol, which is not built. */
    session->skipping = true;
    return send_error(session->fd, PG_SQLSTATE_NOT_IMPLEMENTED,
                      "extended query protocol is not supported");
}

void pg_handle_connection(int fd, Table *table)
{
    PgBuffer body;
    StartupParams params;
    char type;
    Session session = {fd, table, false};

    pg_buffer_init(&body);
    if (handshake(fd, &body, &params)) {
        while (pg_recv_message(fd, &type, &body) && type != PG_MESSAGE_TERMINATE) {
            if (!handle_message(&session, type, &body)) {
                break;
            }
        }
    }
    pg_buffer_free(&body);
}
