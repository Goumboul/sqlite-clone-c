#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btree/btree.h"
#include "query.h"

static bool cursor_points_at_key(Cursor *cursor, uint32_t key)
{
    void *node = pager_get_page(cursor->table->pager, cursor->page_num);

    return cursor->cell_num < leaf_node_get_num_cells(node)
           && leaf_node_get_key(node, cursor->cell_num) == key;
}

static bool insert_fits(Cursor *cursor, Table *table)
{
    void *node = pager_get_page(table->pager, cursor->page_num);

    if (leaf_node_get_num_cells(node) < LEAF_NODE_MAX_CELLS) {
        return true;
    }
    return table->pager->num_pages + btree_insert_page_budget(table)
           <= TABLE_MAX_PAGES;
}

static ExecuteResult make_result(ExecuteStatus status, uint32_t row_count)
{
    ExecuteResult result = {status, row_count};
    return result;
}

static ExecuteResult execute_insert(Query *query, Table *table)
{
    uint32_t key = query->row.id;
    Cursor *cursor = table_find(table, key);
    ExecuteResult result = make_result(EXECUTE_SUCCESS, 1);

    if (cursor_points_at_key(cursor, key)) {
        result = make_result(EXECUTE_DUPLICATE_KEY, 0);
    } else if (!insert_fits(cursor, table)) {
        result = make_result(EXECUTE_TABLE_FULL, 0);
    } else {
        leaf_node_insert(cursor, key, &query->row);
    }

    free(cursor);
    return result;
}

static ExecuteResult execute_select(Table *table, RowHandler on_row, void *ctx)
{
    Cursor *cursor = table_start(table);
    ExecuteResult result = make_result(EXECUTE_SUCCESS, 0);
    Row row;

    while (!cursor->end_of_table) {
        deserialize_row(cursor_value(cursor), &row);
        on_row(&row, ctx);
        result.row_count++;
        cursor_advance(cursor);
    }

    free(cursor);
    return result;
}

ExecuteResult execute_query(Query *query, Table *table, RowHandler on_row,
                            void *ctx)
{
    if (query->kind == QUERY_SELECT) {
        return execute_select(table, on_row, ctx);
    }
    return execute_insert(query, table);
}

static const char *const COMPILE_ERROR_MESSAGES[] = {
    [COMPILE_SYNTAX_ERROR] = "Syntax error. Could not parse statement.\n",
    [COMPILE_STRING_TOO_LONG] = "String is too long.\n",
    [COMPILE_NEGATIVE_ID] = "ID must be positive.\n",
    [COMPILE_ID_TOO_LARGE] = "ID is too large.\n",
};

static const char *const EXECUTE_MESSAGES[] = {
    [EXECUTE_SUCCESS] = "Executed.\n",
    [EXECUTE_DUPLICATE_KEY] = "Error: Duplicate key.\n",
    [EXECUTE_TABLE_FULL] = "Error: Table full.\n",
};

const char *compile_status_message(CompileStatus status)
{
    return COMPILE_ERROR_MESSAGES[status];
}

const char *execute_status_message(ExecuteStatus status)
{
    return EXECUTE_MESSAGES[status];
}

static void dot_exit(LineBuffer *line, Table *table)
{
    bool closed = table_close(table);
    line_buffer_free(line);
    exit(closed ? EXIT_SUCCESS : EXIT_FAILURE);
}

static void dot_btree(LineBuffer *line, Table *table)
{
    (void)line;
    printf("Tree:\n");
    print_tree(table->pager, table->root_page_num, 0);
}

static void dot_constants(LineBuffer *line, Table *table)
{
    (void)line;
    (void)table;
    printf("Constants:\n");
    print_constants();
}

static const struct {
    const char *name;
    void (*run)(LineBuffer *line, Table *table);
} DOT_COMMANDS[] = {
    {".exit", dot_exit},
    {".btree", dot_btree},
    {".constants", dot_constants},
};

DotCommandStatus handle_dot_command(LineBuffer *line, Table *table)
{
    size_t count = sizeof(DOT_COMMANDS) / sizeof(DOT_COMMANDS[0]);

    for (size_t i = 0; i < count; i++) {
        if (strcmp(line->buffer, DOT_COMMANDS[i].name) == 0) {
            DOT_COMMANDS[i].run(line, table);
            return DOT_COMMAND_OK;
        }
    }
    return DOT_COMMAND_UNKNOWN;
}

static CompileStatus parse_id(const char *text, uint32_t *id)
{
    char *end = NULL;
    errno = 0;
    long value = strtol(text, &end, 10);

    if (end == text || *end != '\0') {
        return COMPILE_SYNTAX_ERROR;
    }
    if (value < 0) {
        return COMPILE_NEGATIVE_ID;
    }
    if (errno == ERANGE || value > UINT32_MAX) {
        return COMPILE_ID_TOO_LARGE;
    }
    *id = (uint32_t)value;
    return COMPILE_OK;
}

static CompileStatus compile_insert(LineBuffer *line, Query *query)
{
    strtok(line->buffer, " ");
    char *id_text = strtok(NULL, " ");
    char *username = strtok(NULL, " ");
    char *email = strtok(NULL, " ");

    if (id_text == NULL || username == NULL || email == NULL
        || strtok(NULL, " ") != NULL) {
        return COMPILE_SYNTAX_ERROR;
    }

    CompileStatus status = parse_id(id_text, &query->row.id);
    if (status != COMPILE_OK) {
        return status;
    }
    if (strlen(username) > COLUMN_USERNAME_SIZE
        || strlen(email) > COLUMN_EMAIL_SIZE) {
        return COMPILE_STRING_TOO_LONG;
    }

    strcpy(query->row.username, username);
    strcpy(query->row.email, email);
    query->kind = QUERY_INSERT;
    return COMPILE_OK;
}

/* Removes leading and trailing spaces in place and returns the first char. */
static char *trim_spaces(char *text)
{
    while (isspace((unsigned char)*text)) {
        text++;
    }
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) {
        len--;
    }
    text[len] = '\0';
    return text;
}

static bool is_single_word(const char *text)
{
    return text[0] != '\0' && strcspn(text, " \t") == strlen(text);
}

static bool is_pragma_statement(const char *text)
{
    return strncmp(text, "pragma", 6) == 0
           && (text[6] == '\0' || isspace((unsigned char)text[6]));
}

static CompileStatus compile_pragma(LineBuffer *line, Query *query)
{
    char *body = line->buffer + strlen("pragma");
    char *equals = strchr(body, '=');
    char *name = NULL;
    char *value = NULL;

    if (equals != NULL) {
        *equals = '\0';
        value = equals + 1;
    }
    name = trim_spaces(body);
    if (!is_single_word(name)) {
        return COMPILE_SYNTAX_ERROR;
    }
    if (value != NULL) {
        value = trim_spaces(value);
        if (!is_single_word(value)) {
            return COMPILE_SYNTAX_ERROR;
        }
    }

    query->kind = QUERY_PRAGMA;
    query->pragma_name = name;
    query->pragma_is_write = (value != NULL);
    return COMPILE_OK;
}

static void trim_statement(LineBuffer *line)
{
    char *start = line->buffer;
    while (isspace((unsigned char)*start)) {
        start++;
    }
    memmove(line->buffer, start, strlen(start) + 1);

    size_t len = strlen(line->buffer);
    while (len > 0 && isspace((unsigned char)line->buffer[len - 1])) {
        len--;
    }
    if (len > 0 && line->buffer[len - 1] == ';') {
        len--;
    }
    while (len > 0 && isspace((unsigned char)line->buffer[len - 1])) {
        len--;
    }
    line->buffer[len] = '\0';
}

CompileStatus compile_query(LineBuffer *line, Query *query)
{
    trim_statement(line);
    if (is_pragma_statement(line->buffer)) {
        return compile_pragma(line, query);
    }
    if (strncmp(line->buffer, "insert", 6) == 0) {
        return compile_insert(line, query);
    }
    if (strcmp(line->buffer, "select") == 0) {
        query->kind = QUERY_SELECT;
        return COMPILE_OK;
    }
    return COMPILE_UNKNOWN_QUERY;
}
