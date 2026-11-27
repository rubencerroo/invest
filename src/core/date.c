#include "date.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

/* Algoritmo de Fliegel & Van Flandern (gregoriano proléptico). */

bool date_is_valid_ymd(int y, int m, int d)
{
    static const int days[13] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (y < 1600 || y > 3000 || m < 1 || m > 12 || d < 1) return false;
    int dm = days[m];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) dm = 29;
    return d <= dm;
}

Date date_from_ymd(int y, int m, int d)
{
    if (!date_is_valid_ymd(y, m, d)) return DATE_INVALID;
    int a = (14 - m) / 12;
    int y2 = y + 4800 - a;
    int m2 = m + 12 * a - 3;
    return d + (153 * m2 + 2) / 5 + 365 * y2 + y2 / 4 - y2 / 100 + y2 / 400 - 32045;
}

void date_to_ymd(Date jd, int *y, int *m, int *d)
{
    int a = jd + 32044;
    int b = (4 * a + 3) / 146097;
    int c = a - 146097 * b / 4;
    int dd = (4 * c + 3) / 1461;
    int e = c - 1461 * dd / 4;
    int mm = (5 * e + 2) / 153;
    if (d) *d = e - (153 * mm + 2) / 5 + 1;
    if (m) *m = mm + 3 - 12 * (mm / 10);
    if (y) *y = 100 * b + dd - 4800 + mm / 10;
}

int date_year(Date jd) { int y; date_to_ymd(jd, &y, NULL, NULL); return y; }

Err date_parse(const char *s, Date *out)
{
    if (!s || !out) return ERR_ARG;
    int y = 0, m = 0, d = 0;
    char sep1 = 0, sep2 = 0;
    if (sscanf(s, "%4d%c%2d%c%2d", &y, &sep1, &m, &sep2, &d) != 5)
        return err_setf(ERR_PARSE, "fecha no reconocida: '%s'", s);
    if ((sep1 != '-' && sep1 != '/') || sep1 != sep2)
        return err_setf(ERR_PARSE, "separador de fecha inválido en '%s'", s);
    Date jd = date_from_ymd(y, m, d);
    if (jd == DATE_INVALID) return err_setf(ERR_PARSE, "fecha fuera de rango: '%s'", s);
    *out = jd;
    return OK;
}

char *date_format(Date jd, char *buf, size_t n)
{
    if (!buf || n < 11) return NULL;
    if (jd == DATE_INVALID) { snprintf(buf, n, "----------"); return buf; }
    int y, m, d;
    date_to_ymd(jd, &y, &m, &d);
    snprintf(buf, n, "%04d-%02d-%02d", y, m, d);
    return buf;
}

Date date_today(void)
{
    time_t t = time(NULL);
    struct tm lt;
#if defined(_WIN32)
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    return date_from_ymd(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
}

int date_weekday(Date jd) { return (int)(((jd % 7) + 7) % 7); }  /* JD 0 = lunes */

bool date_is_weekend(Date jd) { int w = date_weekday(jd); return w == 5 || w == 6; }

Date date_add_months(Date jd, int months)
{
    int y, m, d;
    date_to_ymd(jd, &y, &m, &d);
    int total = (y * 12 + (m - 1)) + months;
    int ny = total / 12, nm = total % 12 + 1;
    while (d > 28 && !date_is_valid_ymd(ny, nm, d)) d--;
    return date_from_ymd(ny, nm, d);
}
