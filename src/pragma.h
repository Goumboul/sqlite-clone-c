#ifndef PRAGMA_H
#define PRAGMA_H

#include "query.h"
#include "table.h"

/* Runs a QUERY_PRAGMA statement and prints its output. */
void pragma_run(const Query *query, Table *table);

#endif
