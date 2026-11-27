#include "money.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

Cents money_parse(const char *s, bool *ok)
{
    if (ok) *ok = false;
    if (!s) return 0;

    /* 1. Quedarse sólo con signo, dígitos y separadores. Así "1.000 €",
     *    "1 000", "EUR 1.000" y "1.000EUR" son la misma cosa. */
    char buf[64];
    size_t n = 0;
    bool negative = false;
    bool seen_digit = false;
    for (const char *p = s; *p && n + 1 < sizeof buf; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '-' && !seen_digit) { negative = true; continue; }
        if (c == '+') continue;
        if (isdigit(c)) { buf[n++] = (char)c; seen_digit = true; continue; }
        if (c == '.' || c == ',') { buf[n++] = (char)c; continue; }
        /* Cualquier otra cosa (espacios, €, letras) se ignora. */
    }
    buf[n] = '\0';
    if (!seen_digit) return 0;

    /* 2. Decidir cuál de los dos separadores es el decimal. */
    char *last_dot   = strrchr(buf, '.');
    char *last_comma = strrchr(buf, ',');
    char *dec = NULL;

    if (last_dot && last_comma) {
        /* Los dos presentes: manda el último. 1.000,50 y 1,000.50 funcionan. */
        dec = last_dot > last_comma ? last_dot : last_comma;
    } else if (last_dot || last_comma) {
        char *sep = last_dot ? last_dot : last_comma;
        size_t after = strlen(sep + 1);
        bool only_one = (strchr(buf, sep[0]) == sep);
        /* Tres cifras detrás y dígitos delante: es separador de miles.
         * "1.000" son mil euros, no uno. */
        if (after == 3 && only_one && sep != buf) dec = NULL;
        else dec = sep;
    }

    /* 3. Construir el número: enteros antes del decimal, céntimos después. */
    long long units = 0;
    int cents = 0;
    for (char *p = buf; *p; p++) {
        if (p == dec) break;
        if (isdigit((unsigned char)*p)) {
            if (units > 90000000000000LL) break;   /* desbordar no, gracias */
            units = units * 10 + (*p - '0');
        }
    }
    if (dec) {
        int got = 0;
        for (char *p = dec + 1; *p && got < 2; p++) {
            if (!isdigit((unsigned char)*p)) continue;
            cents = cents * 10 + (*p - '0');
            got++;
        }
        if (got == 1) cents *= 10;      /* "1,5" son 1,50 */
    }

    Cents out = units * 100 + cents;
    if (negative) out = -out;
    if (ok) *ok = true;
    return out;
}

const char *money_format(Cents c, char *buf, size_t n)
{
    if (!buf || n == 0) return "";
    bool neg = c < 0;
    unsigned long long v = (unsigned long long)(neg ? -c : c);
    unsigned long long units = v / 100;
    unsigned cents = (unsigned)(v % 100);

    /* Miles con punto, decimales con coma: el formato que espera leer. */
    char digits[32];
    int nd = snprintf(digits, sizeof digits, "%llu", units);
    if (nd < 0) nd = 0;

    char grouped[48];
    int gi = 0;
    for (int i = 0; i < nd && gi + 2 < (int)sizeof grouped; i++) {
        if (i > 0 && (nd - i) % 3 == 0) grouped[gi++] = '.';
        grouped[gi++] = digits[i];
    }
    grouped[gi] = '\0';

    snprintf(buf, n, "%s%s,%02u", neg ? "-" : "", grouped, cents);
    return buf;
}

const char *qty_format(double q, char *buf, size_t n)
{
    if (!buf || n == 0) return "";
    double r = q - (double)(long long)q;
    if (r < 0) r = -r;
    if (r < 1e-9)            snprintf(buf, n, "%.0f", q);
    else if (q >= 1.0)       snprintf(buf, n, "%.2f", q);
    else                     snprintf(buf, n, "%.4f", q);
    /* Coma decimal, como el resto de cifras de la aplicacion. */
    for (char *p = buf; *p; p++) if (*p == '.') *p = ',';
    return buf;
}
