#ifndef PGWIRE_STARTUP_MESSAGE_H
#define PGWIRE_STARTUP_MESSAGE_H

#include <stddef.h>

#define PG_NAME_MAX 64

typedef struct {
    char user[PG_NAME_MAX];
    char database[PG_NAME_MAX];
} StartupParams;

typedef enum {
    STARTUP_PARAMS_OK,
    STARTUP_PARAMS_MALFORMED,
    STARTUP_PARAMS_MISSING_USER
} StartupParseStatus;

StartupParseStatus parse_startup_params(const unsigned char *data, size_t length,
                                        StartupParams *params);

#endif
