#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "btree/integrity.h"
#include "pragma.h"
#include "row.h"

static void pragma_page_size(Table *table)
{
    (void)table;
    printf("%d\n", (int)PAGE_SIZE);
}

/* Pages the pager knows about: what .exit writes to the file. */
static void pragma_page_count(Table *table)
{
    printf("%" PRIu32 "\n", table->pager->num_pages);
}

static void pragma_table_info(Table *table)
{
    (void)table;
    for (size_t i = 0; i < COLUMN_COUNT; i++) {
        printf("%s|%s|%zu\n", COLUMNS[i].name, COLUMNS[i].type,
               COLUMNS[i].size);
    }
}

static void pragma_integrity_check(Table *table)
{
    if (integrity_check(table->pager, table->root_page_num) == 0) {
        printf("ok\n");
    }
}

static const struct {
    const char *name;
    void (*run)(Table *table);
} PRAGMAS[] = {
    {"page_size", pragma_page_size},
    {"page_count", pragma_page_count},
    {"table_info", pragma_table_info},
    {"integrity_check", pragma_integrity_check},
};

void pragma_run(const Query *query, Table *table)
{
    size_t count = sizeof(PRAGMAS) / sizeof(PRAGMAS[0]);

    for (size_t i = 0; i < count; i++) {
        if (strcmp(query->pragma_name, PRAGMAS[i].name) == 0) {
            if (query->pragma_is_write) {
                printf("PRAGMA write is not implemented yet.\n");
                return;
            }
            PRAGMAS[i].run(table);
            return;
        }
    }
    printf("Unknown pragma: %s\n", query->pragma_name);
}
