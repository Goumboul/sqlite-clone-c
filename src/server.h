#ifndef SERVER_H
#define SERVER_H

#include <stdint.h>

#include "table.h"

int server_run(uint16_t port, Table *table);

#endif
