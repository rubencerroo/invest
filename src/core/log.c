#include "log.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static LogLevel g_level = LOG_INFO;
static FILE    *g_file  = NULL;

static const char *const k_tag[] = { "TRACE", "DEBUG", "INFO ", "WARN ", "ERROR" };

void log_set_level(LogLevel lv) { g_level = lv; }
LogLevel log_get_level(void) { return g_level; }

Err log_open_file(const char *path)
{
    if (g_file) fclose(g_file);
    g_file = fopen(path, "a");
    if (!g_file) return err_setf(ERR_IO, "no se puede abrir el log '%s'", path);
    return OK;
}

void log_close(void)
{
    if (g_file) { fclose(g_file); g_file = NULL; }
}

static const char *basename_of(const char *p)
{
    const char *s1 = strrchr(p, '/'), *s2 = strrchr(p, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    return s ? s + 1 : p;
}

void log_write(LogLevel lv, const char *file, int line, const char *fmt, ...)
{
    if (lv < g_level) return;

    char ts[20];
    time_t t = time(NULL);
    struct tm lt;
#if defined(_WIN32)
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &lt);

    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    /* A stderr sin ruido de fichero/línea salvo en debug. */
    if (lv >= LOG_WARN || g_level <= LOG_DEBUG)
        fprintf(stderr, "%s %s %s\n", ts, k_tag[lv], msg);
    else
        fprintf(stderr, "%s\n", msg);

    if (g_file) {
        fprintf(g_file, "%s %s %s:%d %s\n", ts, k_tag[lv], basename_of(file), line, msg);
        fflush(g_file);
    }
}
