/* date.h — fechas de calendario, sin horas ni zonas horarias.
 * Los mercados operan en fechas; meter timestamps con zona es una fuente
 * garantizada de bugs de un día de desfase. Representación: día juliano
 * proléptico gregoriano (entero), que hace triviales las diferencias. */
#ifndef INVEST_DATE_H
#define INVEST_DATE_H

#include <stdbool.h>
#include <stddef.h>
#include "err.h"

typedef int Date;              /* día juliano; DATE_INVALID si no válida */
#define DATE_INVALID 0

Date date_from_ymd(int y, int m, int d);
void date_to_ymd(Date jd, int *y, int *m, int *d);

/* "YYYY-MM-DD" (también acepta "YYYY/MM/DD"). */
Err  date_parse(const char *s, Date *out);
/* Escribe "YYYY-MM-DD" en buf (>= 11 bytes). Devuelve buf. */
char *date_format(Date jd, char *buf, size_t n);

Date date_today(void);
static inline Date date_add_days(Date jd, int n) { return jd + n; }
static inline int  date_diff_days(Date a, Date b) { return a - b; }

int  date_weekday(Date jd);        /* 0=lunes .. 6=domingo */
bool date_is_weekend(Date jd);
int  date_year(Date jd);
bool date_is_valid_ymd(int y, int m, int d);

/* Añade meses/años conservando fin de mes cuando corresponde. */
Date date_add_months(Date jd, int months);

#endif
