#include "err.h"
#include <stdarg.h>
#include <stdio.h>

static char g_msg[512];

static const char *const k_names[ERR__COUNT] = {
    "OK", "ERR_ARG", "ERR_MEM", "ERR_IO", "ERR_HTTP", "ERR_PARSE",
    "ERR_DATA", "ERR_DB", "ERR_MATH", "ERR_CONFIG", "ERR_NOTFOUND"
};

const char *err_name(Err e)
{
    if (e < 0 || e >= ERR__COUNT) return "ERR_?";
    return k_names[e];
}

Err err_setf(Err e, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_msg, sizeof g_msg, fmt, ap);
    va_end(ap);
    return e;
}

const char *err_msg(void) { return g_msg; }

void err_clear(void) { g_msg[0] = '\0'; }
