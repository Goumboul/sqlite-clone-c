#include <stdio.h>
#include <stdlib.h>

#include "query.h"
#include "repl.h"
#include "table.h"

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

static void print_row_handler(Row *row, void *ctx)
{
    (void)ctx;
    print_row(row);
}

static void report_compile_error(CompileStatus status, const LineBuffer *line)
{
    if (status == COMPILE_UNKNOWN_QUERY) {
        printf("Unrecognized keyword at start of '%s'.\n", line->buffer);
        return;
    }
    printf("%s", COMPILE_ERROR_MESSAGES[status]);
}

static void process_line(LineBuffer *line, Table *table)
{
    if (line->buffer[0] == '.') {
        if (handle_dot_command(line, table) == DOT_COMMAND_UNKNOWN) {
            printf("Command not found: '%s'.\n", line->buffer);
        }
        return;
    }

    Query query;
    CompileStatus status = compile_query(line, &query);
    if (status != COMPILE_OK) {
        report_compile_error(status, line);
        return;
    }
    ExecuteStatus result = execute_query(&query, table, print_row_handler, NULL);
    printf("%s", EXECUTE_MESSAGES[result]);
}

static void run_repl(LineBuffer *line, Table *table)
{
    for (;;) {
        show_prompt();
        if (!read_line(line)) {
            printf("Error reading input\n");
            table_close(table);
            line_buffer_free(line);
            exit(EXIT_FAILURE);
        }
        process_line(line, table);
    }
}

int main(int argc, char *argv[])
{
    if (argc < 2) {
        printf("Must supply a database filename.\n");
        exit(EXIT_FAILURE);
    }

    LineBuffer *line = line_buffer_create();
    Table *table = table_open(argv[1]);
    run_repl(line, table);
}
