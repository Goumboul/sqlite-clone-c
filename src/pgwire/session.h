#ifndef PGWIRE_SESSION_H
#define PGWIRE_SESSION_H

#include "table.h"

void pg_handle_connection(int fd, Table *table);

#endif
