#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "query.h"
#include "repl.h"
#include "server.h"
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

static int parse_port(const char *text)
{
    char *end = NULL;
    long port;

    errno = 0;
    port = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || port < 1 || port > 65535) {
        return -1;
    }
    return (int)port;
}

static void serve_database(int port, const char *filename)
{
    Table *table = table_open(filename);
    exit(server_run((uint16_t)port, table));
}

int main(int argc, char *argv[])
{
    if (argc >= 2 && strcmp(argv[1], "--serve") == 0) {
        if (argc != 4) {
            printf("Usage: %s --serve <port> <filename>\n", argv[0]);
            exit(EXIT_FAILURE);
        }
        int port = parse_port(argv[2]);
        if (port < 0) {
            printf("Invalid port: '%s'.\n", argv[2]);
            exit(EXIT_FAILURE);
        }
        serve_database(port, argv[3]);
    }
    if (argc < 2) {
        printf("Must supply a database filename.\n");
        exit(EXIT_FAILURE);
    }

    LineBuffer *line = line_buffer_create();
    Table *table = table_open(argv[1]);
    run_repl(line, table);
}
