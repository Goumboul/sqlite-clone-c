#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "bytes.h"
#include "row.h"

/* Names and types are the only literals; sizes come from the row macros. */
const ColumnInfo COLUMNS[COLUMN_COUNT] = {
    {"id", "integer", ID_SIZE},
    {"username", "text", USERNAME_SIZE},
    {"email", "text", EMAIL_SIZE},
};

void serialize_row(Row *source, void *destination)
{
    char *dest = destination;

    write_u32(dest, ID_OFFSET, source->id);
    memcpy(dest + USERNAME_OFFSET, source->username, USERNAME_SIZE);
    memcpy(dest + EMAIL_OFFSET, source->email, EMAIL_SIZE);
}

void deserialize_row(void *source, Row *destination)
{
    char *src = source;

    destination->id = read_u32(src, ID_OFFSET);
    memcpy(destination->username, src + USERNAME_OFFSET, USERNAME_SIZE);
    memcpy(destination->email, src + EMAIL_OFFSET, EMAIL_SIZE);
}

void print_row(Row *row)
{
    printf("(%" PRIu32 ", %s, %s)\n", row->id, row->username, row->email);
}
