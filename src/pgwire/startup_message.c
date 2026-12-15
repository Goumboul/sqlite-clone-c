#include <stdbool.h>
#include <string.h>

#include "pgwire/startup_message.h"

static bool name_equals(const unsigned char *name, size_t length,
                        const char *expected)
{
    return length == strlen(expected) && memcmp(name, expected, length) == 0;
}

static bool read_cstring(const unsigned char *cursor, const unsigned char *end,
                         const unsigned char **text, size_t *length)
{
    const unsigned char *terminator = memchr(cursor, '\0', (size_t)(end - cursor));

    if (terminator == NULL) {
        return false;
    }
    *text = cursor;
    *length = (size_t)(terminator - cursor);
    return true;
}

static bool copy_value(char *field, const unsigned char *value, size_t length)
{
    if (length >= PG_NAME_MAX) {
        return false;
    }
    memcpy(field, value, length);
    field[length] = '\0';
    return true;
}

static StartupParseStatus store_param(const unsigned char *name, size_t name_length,
                                      const unsigned char *value,
                                      size_t value_length, StartupParams *params)
{
    bool stored = true;

    if (name_equals(name, name_length, "user")) {
        stored = copy_value(params->user, value, value_length);
    } else if (name_equals(name, name_length, "database")) {
        stored = copy_value(params->database, value, value_length);
    }
    return stored ? STARTUP_PARAMS_OK : STARTUP_PARAMS_MALFORMED;
}

static StartupParseStatus parse_param_pair(const unsigned char **cursor,
                                           const unsigned char *end,
                                           StartupParams *params)
{
    const unsigned char *name;
    const unsigned char *value;
    size_t name_length;
    size_t value_length;

    if (!read_cstring(*cursor, end, &name, &name_length)) {
        return STARTUP_PARAMS_MALFORMED;
    }
    *cursor = name + name_length + 1;
    if (!read_cstring(*cursor, end, &value, &value_length)) {
        return STARTUP_PARAMS_MALFORMED;
    }
    *cursor = value + value_length + 1;
    return store_param(name, name_length, value, value_length, params);
}

StartupParseStatus parse_startup_params(const unsigned char *data, size_t length,
                                        StartupParams *params)
{
    const unsigned char *cursor = data;
    const unsigned char *end = data + length;
    StartupParseStatus status;

    params->user[0] = '\0';
    params->database[0] = '\0';

    while (cursor < end && *cursor != '\0') {
        status = parse_param_pair(&cursor, end, params);
        if (status != STARTUP_PARAMS_OK) {
            return status;
        }
    }
    if (cursor == end) {
        return STARTUP_PARAMS_MALFORMED;
    }
    cursor++;
    if (cursor != end) {
        return STARTUP_PARAMS_MALFORMED;
    }
    if (params->user[0] == '\0') {
        return STARTUP_PARAMS_MISSING_USER;
    }
    if (params->database[0] == '\0') {
        strcpy(params->database, params->user);
    }
    return STARTUP_PARAMS_OK;
}
