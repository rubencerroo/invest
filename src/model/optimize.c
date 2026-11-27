#include "optimize.h"
#include "../analytics/stats.h"
#include "../core/log.h"

#include <math.h>
#include <string.h>

static const char *const k_names[OPT__COUNT] = {
    "equal", "invvol", "riskparity", "markowitz", "hrp"
};

const char *opt_method_name(OptMethod m)
{
    return (m >= 0 && m < OPT__COUNT) ? k_names[m] : "?";
}

OptMethod opt_method_parse(const char *s)
{
    if (!s) return OPT__COUNT;
    for (int i = 0; i < OPT__COUNT; i++)
        if (strcmp(k_names[i], s) == 0) return (OptMethod)i;
    return OPT__COUNT;
}

void opt_default_constraints(OptConstraints *c)
{
    memset(c, 0, sizeof *c);
    c->max_weight       = 0.08;   /* nada por encima del 8%: ver research/01 */
    c->min_weight       = 0.005;  /* por debajo, la comisión se come el ajuste */
    c->max_sector_weight = 0.25;
    c->risk_aversion    = 3.0;
    c->max_iter         = 1000;
}

static void normalize(double *w, size_t n)
{
    double s = 0;
    for (size_t i = 0; i < n; i++) { if (w[i] < 0) w[i] = 0; s += w[i]; }
    if (s <= 0) { for (size_t i = 0; i < n; i++) w[i] = 1.0 / (double)n; return; }
    for (size_t i = 0; i < n; i++) w[i] /= s;
}

Err opt_apply_constraints(double *w, size_t n, const int *sector, const OptConstraints *c)
{
    if (!w || n == 0) return ERR_ARG;
    normalize(w, n);
    if (!c) return OK;

    /* Recorte iterativo: al recortar los que se pasan y repartir el exceso,
     * otros pueden pasarse a su vez. Converge rápido. */
    double cap = c->max_weight > 0 ? c->max_weight : 1.0;
    if (cap * (double)n < 1.0 - 1e-12) {
        /* Con este límite es imposible sumar 1: se relaja al mínimo viable y
         * se avisa, en vez de devolver pesos que no suman uno. */
        LOG_W("max_weight %.3f con %zu activos no permite sumar 1; se usa %.3f",
              cap, n, 1.0 / (double)n);
        cap = 1.0 / (double)n;
    }

    for (int it = 0; it < 50; it++) {
        double excess = 0;
        size_t n_free = 0;
        for (size_t i = 0; i < n; i++) {
            if (w[i] > cap) { excess += w[i] - cap; w[i] = cap; }
            else if (w[i] < cap - 1e-12) n_free++;
        }
        if (excess <= 1e-12 || n_free == 0) break;

        /* El exceso se reparte proporcionalmente entre los que aún tienen
         * hueco, no a partes iguales: conserva la forma de la solución. */
        double free_sum = 0;
        for (size_t i = 0; i < n; i++) if (w[i] < cap - 1e-12) free_sum += w[i];
        if (free_sum <= 0) {
            for (size_t i = 0; i < n; i++)
                if (w[i] < cap - 1e-12) w[i] += excess / (double)n_free;
        } else {
            for (size_t i = 0; i < n; i++)
                if (w[i] < cap - 1e-12) w[i] += excess * (w[i] / free_sum);
        }
    }

    /* Límite sectorial: se escala el sector que se pasa y se renormaliza. */
    if (sector && c->max_sector_weight > 0) {
        for (int it = 0; it < 20; it++) {
            bool changed = false;
            for (int s = 0; s < 64; s++) {
                double sw = 0;
                for (size_t i = 0; i < n; i++) if (sector[i] == s) sw += w[i];
                if (sw <= c->max_sector_weight + 1e-12 || sw <= 0) continue;
                double k = c->max_sector_weight / sw;
                for (size_t i = 0; i < n; i++) if (sector[i] == s) w[i] *= k;
                changed = true;
            }
            normalize(w, n);
            if (!changed) break;
        }
    }

    /* Posiciones testimoniales fuera: una del 0,2% no cambia nada y sí cuesta
     * una comisión y una línea en la declaración. */
    if (c->min_weight > 0) {
        bool dropped = false;
        for (size_t i = 0; i < n; i++)
            if (w[i] > 0 && w[i] < c->min_weight) { w[i] = 0; dropped = true; }
        if (dropped) normalize(w, n);
    }
    return OK;
}

/* ------------------------------------------------------------- metodos --- */

static void w_equal(double *w, size_t n)
{
    for (size_t i = 0; i < n; i++) w[i] = 1.0 / (double)n;
}

static void w_invvol(double *w, const CovMatrix *cov)
{
    for (size_t i = 0; i < cov->n; i++)
        w[i] = (cov->vol[i] > 0) ? 1.0 / cov->vol[i] : 0.0;
    normalize(w, cov->n);
}

/* Risk parity por iteración de punto fijo: se busca que w_i*(Sw)_i sea igual
 * para todos. Converge en pocas decenas de iteraciones y no necesita invertir
 * nada, que es su gracia frente a Markowitz. */
static Err w_riskparity(double *w, const CovMatrix *cov, int max_iter)
{
    size_t n = cov->n;
    for (size_t i = 0; i < n; i++) w[i] = 1.0 / (double)n;

    for (int it = 0; it < max_iter; it++) {
        double sp2 = 0;
        for (size_t i = 0; i < n; i++)
            for (size_t j = 0; j < n; j++) sp2 += w[i] * w[j] * cov_at(cov, i, j);
        if (sp2 <= 0) return err_setf(ERR_MATH, "varianza no positiva en risk parity");

        double target = sp2 / (double)n;
        double max_rel = 0;
        for (size_t i = 0; i < n; i++) {
            double sw = 0;
            for (size_t j = 0; j < n; j++) sw += cov_at(cov, i, j) * w[j];
            double ctr = w[i] * sw;
            if (sw <= 0) continue;
            double neww = w[i] * (target / ctr);
            double rel = fabs(neww - w[i]) / (w[i] > 0 ? w[i] : 1.0);
            if (rel > max_rel) max_rel = rel;
            w[i] = neww;
        }
        normalize(w, n);
        if (max_rel < 1e-8) return OK;
    }
    LOG_D("risk parity: alcanzado el maximo de iteraciones");
    return OK;
}

/* Markowitz por gradiente proyectado con restricciones de caja. No se invierte
 * la matriz: el gradiente basta y evita el desastre numérico de una covarianza
 * casi singular. */
static Err w_markowitz(double *w, const CovMatrix *cov, const double *mu,
                       const OptConstraints *c)
{
    size_t n = cov->n;
    double lambda = c->risk_aversion > 0 ? c->risk_aversion : 3.0;
    double cap = c->max_weight > 0 ? c->max_weight : 1.0;
    if (cap * (double)n < 1.0) cap = 1.0 / (double)n;

    for (size_t i = 0; i < n; i++) w[i] = 1.0 / (double)n;

    /* Paso derivado de la escala de la covarianza: fijarlo a ojo hace que el
     * método converja o diverja según el activo, que es inaceptable. */
    double scale = 0;
    for (size_t i = 0; i < n; i++) scale += cov_at(cov, i, i);
    scale = scale > 0 ? scale / (double)n : 1.0;
    double step = 0.5 / (lambda * scale + 1e-12);

    for (int it = 0; it < c->max_iter; it++) {
        double maxchg = 0;
        for (size_t i = 0; i < n; i++) {
            double sw = 0;
            for (size_t j = 0; j < n; j++) sw += cov_at(cov, i, j) * w[j];
            double grad = (mu ? mu[i] : 0.0) - lambda * sw;
            double nw = w[i] + step * grad;
            if (nw < 0) nw = 0;
            if (nw > cap) nw = cap;
            double chg = fabs(nw - w[i]);
            if (chg > maxchg) maxchg = chg;
            w[i] = nw;
        }
        normalize(w, n);
        if (maxchg < 1e-10) break;
    }
    return OK;
}

/* ------------------------------------------------------------------ HRP --- */

/* Clustering aglomerativo con enlace simple sobre la distancia de correlación,
 * y recorrido del dendrograma para obtener el orden cuasi-diagonal. */
Err cluster_order(Arena *a, const CovMatrix *cov, size_t *order_out)
{
    size_t n = cov->n;
    if (n == 0) return ERR_ARG;
    if (n == 1) { order_out[0] = 0; return OK; }

    size_t mark = arena_mark(a);
    double *d = ARENA_ARR(a, double, n * n);
    if (!d) { arena_release(a, mark); return ERR_MEM; }

    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++) {
            double rho = cov_corr(cov, i, j);
            if (IS_NA(rho)) rho = 0;
            if (rho > 1) rho = 1;
            if (rho < -1) rho = -1;
            d[i * n + j] = sqrt(0.5 * (1.0 - rho));
        }

    /* Cada cluster es una lista de índices; se fusionan los dos más cercanos.
     * Al fusionar se concatenan las listas, y eso ES el orden del dendrograma. */
    size_t *members = ARENA_ARR(a, size_t, n * n);
    size_t *count = ARENA_ARR(a, size_t, n);
    bool *alive = ARENA_ARR(a, bool, n);
    if (!members || !count || !alive) { arena_release(a, mark); return ERR_MEM; }

    for (size_t i = 0; i < n; i++) {
        members[i * n] = i;
        count[i] = 1;
        alive[i] = true;
    }

    for (size_t step = 0; step + 1 < n; step++) {
        double best = 1e300;
        size_t bi = 0, bj = 0;
        for (size_t i = 0; i < n; i++) {
            if (!alive[i]) continue;
            for (size_t j = i + 1; j < n; j++) {
                if (!alive[j]) continue;
                /* Enlace simple: distancia mínima entre miembros. */
                double dmin = 1e300;
                for (size_t x = 0; x < count[i]; x++)
                    for (size_t y = 0; y < count[j]; y++) {
                        double v = d[members[i * n + x] * n + members[j * n + y]];
                        if (v < dmin) dmin = v;
                    }
                if (dmin < best) { best = dmin; bi = i; bj = j; }
            }
        }
        for (size_t y = 0; y < count[bj]; y++)
            members[bi * n + count[bi] + y] = members[bj * n + y];
        count[bi] += count[bj];
        alive[bj] = false;
    }

    size_t root = 0;
    for (size_t i = 0; i < n; i++) if (alive[i]) { root = i; break; }
    for (size_t i = 0; i < n; i++) order_out[i] = members[root * n + i];

    arena_release(a, mark);
    return OK;
}

/* Varianza de un subconjunto con pesos inverse-variance internos. */
static double cluster_var(const CovMatrix *cov, const size_t *idx, size_t k)
{
    double wsum = 0;
    double w[256];
    if (k > 256) k = 256;
    for (size_t i = 0; i < k; i++) {
        double v = cov_at(cov, idx[i], idx[i]);
        w[i] = v > 0 ? 1.0 / v : 0.0;
        wsum += w[i];
    }
    if (wsum <= 0) return 0;
    for (size_t i = 0; i < k; i++) w[i] /= wsum;

    double var = 0;
    for (size_t i = 0; i < k; i++)
        for (size_t j = 0; j < k; j++)
            var += w[i] * w[j] * cov_at(cov, idx[i], idx[j]);
    return var;
}

static void hrp_bisect(const CovMatrix *cov, const size_t *order,
                       size_t lo, size_t hi, double alloc, double *w)
{
    size_t k = hi - lo;
    if (k == 0) return;
    if (k == 1) { w[order[lo]] = alloc; return; }

    size_t mid = lo + k / 2;
    double v1 = cluster_var(cov, order + lo, mid - lo);
    double v2 = cluster_var(cov, order + mid, hi - mid);

    /* El reparto va inversamente a la varianza de cada mitad. */
    double a1 = (v1 + v2 > 0) ? 1.0 - v1 / (v1 + v2) : 0.5;
    hrp_bisect(cov, order, lo, mid, alloc * a1, w);
    hrp_bisect(cov, order, mid, hi, alloc * (1.0 - a1), w);
}

static Err w_hrp(Arena *a, double *w, const CovMatrix *cov)
{
    size_t n = cov->n;
    size_t mark = arena_mark(a);
    size_t *order = ARENA_ARR(a, size_t, n);
    if (!order) { arena_release(a, mark); return ERR_MEM; }

    Err e = cluster_order(a, cov, order);
    if (e != OK) { arena_release(a, mark); return e; }

    for (size_t i = 0; i < n; i++) w[i] = 0;
    hrp_bisect(cov, order, 0, n, 1.0, w);
    normalize(w, n);

    arena_release(a, mark);
    return OK;
}

/* ------------------------------------------------------------ despacho --- */

Err opt_weights(Arena *a, OptMethod m, const CovMatrix *cov,
                const double *expected, const int *sector,
                const OptConstraints *c, double *w_out)
{
    if (!cov || !w_out || cov->n == 0) return ERR_ARG;
    OptConstraints def;
    if (!c) { opt_default_constraints(&def); c = &def; }

    size_t n = cov->n;
    Err e = OK;

    switch (m) {
    case OPT_EQUAL:      w_equal(w_out, n); break;
    case OPT_INVVOL:     w_invvol(w_out, cov); break;
    case OPT_RISKPARITY: e = w_riskparity(w_out, cov, c->max_iter); break;
    case OPT_MARKOWITZ:  e = w_markowitz(w_out, cov, expected, c); break;
    case OPT_HRP:        e = w_hrp(a, w_out, cov); break;
    default:             return err_setf(ERR_ARG, "metodo de optimizacion desconocido");
    }
    if (e != OK) return e;

    return opt_apply_constraints(w_out, n, sector, c);
}
