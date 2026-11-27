#include "stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const double NA = (double)NAN;

size_t nan_count(const double *x, size_t n)
{
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (!IS_NA(x[i])) k++;
    return k;
}

double nan_sum(const double *x, size_t n)
{
    double s = 0;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (!IS_NA(x[i])) { s += x[i]; k++; }
    return k ? s : NA;
}

double nan_mean(const double *x, size_t n)
{
    double s = 0;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (!IS_NA(x[i])) { s += x[i]; k++; }
    return k ? s / (double)k : NA;
}

double nan_min(const double *x, size_t n)
{
    double m = NA;
    for (size_t i = 0; i < n; i++)
        if (!IS_NA(x[i]) && (IS_NA(m) || x[i] < m)) m = x[i];
    return m;
}

double nan_max(const double *x, size_t n)
{
    double m = NA;
    for (size_t i = 0; i < n; i++)
        if (!IS_NA(x[i]) && (IS_NA(m) || x[i] > m)) m = x[i];
    return m;
}

double nan_stdev(const double *x, size_t n)
{
    double mu = nan_mean(x, n);
    if (IS_NA(mu)) return NA;
    double s = 0;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (IS_NA(x[i])) continue;
        double d = x[i] - mu;
        s += d * d;
        k++;
    }
    return k >= 2 ? sqrt(s / (double)(k - 1)) : NA;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* Copia los válidos a scratch y los ordena. Devuelve cuántos hay. */
static size_t sorted_valid(const double *x, size_t n, double *scratch)
{
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (!IS_NA(x[i])) scratch[k++] = x[i];
    if (k) qsort(scratch, k, sizeof(double), cmp_double);
    return k;
}

double nan_percentile(const double *x, size_t n, double p, double *scratch)
{
    size_t k = sorted_valid(x, n, scratch);
    if (k == 0) return NA;
    if (k == 1) return scratch[0];
    if (p <= 0) return scratch[0];
    if (p >= 1) return scratch[k - 1];

    double pos = p * (double)(k - 1);
    size_t lo = (size_t)floor(pos);
    size_t hi = lo + 1 < k ? lo + 1 : k - 1;
    double frac = pos - (double)lo;
    return scratch[lo] + frac * (scratch[hi] - scratch[lo]);
}

double nan_median(const double *x, size_t n, double *scratch)
{
    return nan_percentile(x, n, 0.5, scratch);
}

double nan_mad(const double *x, size_t n, double *scratch)
{
    double med = nan_median(x, n, scratch);
    if (IS_NA(med)) return NA;

    size_t k = 0;
    for (size_t i = 0; i < n; i++)
        if (!IS_NA(x[i])) scratch[k++] = fabs(x[i] - med);
    if (k == 0) return NA;
    qsort(scratch, k, sizeof(double), cmp_double);

    double m = (k % 2) ? scratch[k / 2]
                       : 0.5 * (scratch[k / 2 - 1] + scratch[k / 2]);
    return m * 1.4826;                    /* escala a sigma bajo normalidad */
}

void winsorize(double *x, size_t n, double p, double *scratch)
{
    if (p <= 0 || p >= 0.5) return;
    double lo = nan_percentile(x, n, p, scratch);
    double hi = nan_percentile(x, n, 1.0 - p, scratch);
    if (IS_NA(lo) || IS_NA(hi)) return;
    for (size_t i = 0; i < n; i++) {
        if (IS_NA(x[i])) continue;
        if (x[i] < lo) x[i] = lo;
        else if (x[i] > hi) x[i] = hi;
    }
}

double cagr(double first, double last, double years)
{
    if (IS_NA(first) || IS_NA(last)) return NA;
    if (years <= 0) return NA;
    /* Desde una base negativa o nula el crecimiento compuesto no está definido;
     * devolver un número aquí sería inventárselo. */
    if (first <= 0 || last <= 0) return NA;
    return pow(last / first, 1.0 / years) - 1.0;
}

bool linreg(const double *x, const double *y, size_t n,
            double *slope, double *intercept, double *r2)
{
    double sx = 0, sy = 0;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (IS_NA(x[i]) || IS_NA(y[i])) continue;
        sx += x[i]; sy += y[i]; k++;
    }
    if (k < 3) return false;

    double mx = sx / (double)k, my = sy / (double)k;
    double sxx = 0, sxy = 0, syy = 0;
    for (size_t i = 0; i < n; i++) {
        if (IS_NA(x[i]) || IS_NA(y[i])) continue;
        double dx = x[i] - mx, dy = y[i] - my;
        sxx += dx * dx; sxy += dx * dy; syy += dy * dy;
    }
    if (sxx <= 0) return false;

    double b = sxy / sxx;
    if (slope) *slope = b;
    if (intercept) *intercept = my - b * mx;
    if (r2) *r2 = (syy > 0) ? (sxy * sxy) / (sxx * syy) : NA;
    return true;
}

bool log_trend(const double *y, size_t n, double *growth_rate, double *r2)
{
    if (n == 0) return false;
    double *t = (double *)malloc(n * sizeof(double) * 2);
    if (!t) return false;
    double *ly = t + n;

    for (size_t i = 0; i < n; i++) {
        t[i] = (double)i;
        ly[i] = (!IS_NA(y[i]) && y[i] > 0) ? log(y[i]) : NA;
    }
    double slope = 0;
    bool ok = linreg(t, ly, n, &slope, NULL, r2);
    if (ok && growth_rate) *growth_rate = exp(slope) - 1.0;
    free(t);
    return ok;
}
