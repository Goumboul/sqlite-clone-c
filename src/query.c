#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btree.h"
#include "query.h"

/* ------------------------------------------------------------------------
 * Executing queries
 * ------------------------------------------------------------------------ */

static bool cursor_points_at_key(Cursor *cursor, uint32_t key)
{
    void *node = pager_get_page(cursor->table->pager, cursor->page_num);

    return cursor->cell_num < *leaf_node_num_cells(node)
           && *leaf_node_key(node, cursor->cell_num) == key;
}

/* A leaf with room takes the row directly. A full one needs new pages. */
static bool insert_fits(Cursor *cursor, Table *table)
{
    void *node = pager_get_page(table->pager, cursor->page_num);

    if (*leaf_node_num_cells(node) < LEAF_NODE_MAX_CELLS) {
        return true;
    }
    return table->pager->num_pages + btree_insert_page_budget(table)
           <= TABLE_MAX_PAGES;
}

static ExecuteStatus execute_insert(Query *query, Table *table)
{
    uint32_t key = query->row.id;
    Cursor *cursor = table_find(table, key);
    ExecuteStatus status = EXECUTE_SUCCESS;

    if (cursor_points_at_key(cursor, key)) {
        status = EXECUTE_DUPLICATE_KEY;
    } else if (!insert_fits(cursor, table)) {
        status = EXECUTE_TABLE_FULL;
    } else {
        leaf_node_insert(cursor, key, &query->row);
    }

    free(cursor);
    return status;
}

static ExecuteStatus execute_select(Table *table)
{
    Cursor *cursor = table_start(table);
    Row row;

    while (!cursor->end_of_table) {
        deserialize_row(cursor_value(cursor), &row);
        print_row(&row);
        cursor_advance(cursor);
    }

    free(cursor);
    return EXECUTE_SUCCESS;
}

ExecuteStatus execute_query(Query *query, Table *table)
{
    if (query->kind == QUERY_SELECT) {
        return execute_select(table);
    }
    return execute_insert(query, table);
}

/* ------------------------------------------------------------------------
 * Dot commands
 * ------------------------------------------------------------------------ */

static void dot_exit(LineBuffer *line, Table *table)
{
    table_close(table);
    line_buffer_free(line);
    exit(EXIT_SUCCESS);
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

/* ------------------------------------------------------------------------
 * Compiling statements
 * ------------------------------------------------------------------------ */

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
    strtok(line->buffer, " "); /* skip the "insert" keyword */
    char *id_text = strtok(NULL, " ");
    char *username = strtok(NULL, " ");
    char *email = strtok(NULL, " ");

    if (id_text == NULL || username == NULL || email == NULL) {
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

CompileStatus compile_query(LineBuffer *line, Query *query)
{
    if (strncmp(line->buffer, "insert", 6) == 0) {
        return compile_insert(line, query);
    }
    if (strcmp(line->buffer, "select") == 0) {
        query->kind = QUERY_SELECT;
        return COMPILE_OK;
    }
    return COMPILE_UNKNOWN_QUERY;
}
