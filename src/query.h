#ifndef QUERY_H
#define QUERY_H

#include <stdbool.h>
#include <stdint.h>

#include "repl.h"
#include "row.h"
#include "table.h"

typedef enum {
    DOT_COMMAND_OK,
    DOT_COMMAND_UNKNOWN
} DotCommandStatus;

typedef enum {
    COMPILE_OK,
    COMPILE_UNKNOWN_QUERY,
    COMPILE_SYNTAX_ERROR,
    COMPILE_STRING_TOO_LONG,
    COMPILE_NEGATIVE_ID,
    COMPILE_ID_TOO_LARGE
} CompileStatus;

typedef enum {
    EXECUTE_SUCCESS,
    EXECUTE_DUPLICATE_KEY,
    EXECUTE_TABLE_FULL
} ExecuteStatus;

typedef enum {
    QUERY_INSERT,
    QUERY_SELECT,
    QUERY_PRAGMA
} QueryKind;

typedef struct {
    QueryKind kind;
    Row row;
    /* For QUERY_PRAGMA: points into the line buffer, valid while it lives. */
    const char *pragma_name;
    bool pragma_is_write;
} Query;

typedef void (*RowHandler)(Row *row, void *ctx);

DotCommandStatus handle_dot_command(LineBuffer *line, Table *table);
CompileStatus compile_query(LineBuffer *line, Query *query);
typedef struct {
    ExecuteStatus status;
    uint32_t row_count;
} ExecuteResult;

ExecuteResult execute_query(Query *query, Table *table, RowHandler on_row,
                            void *ctx);
const char *compile_status_message(CompileStatus status);
const char *execute_status_message(ExecuteStatus status);

#endif
