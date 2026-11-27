#ifndef INVEST_LOG_H
#define INVEST_LOG_H

#include "err.h"

typedef enum { LOG_TRACE = 0, LOG_DEBUG, LOG_INFO, LOG_WARN, LOG_ERROR } LogLevel;

void log_set_level(LogLevel lv);
LogLevel log_get_level(void);
Err  log_open_file(const char *path);   /* además de stderr */
void log_close(void);
void log_write(LogLevel lv, const char *file, int line, const char *fmt, ...);

#define LOG_T(...) log_write(LOG_TRACE, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_D(...) log_write(LOG_DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_I(...) log_write(LOG_INFO,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_W(...) log_write(LOG_WARN,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_E(...) log_write(LOG_ERROR, __FILE__, __LINE__, __VA_ARGS__)

#endif
