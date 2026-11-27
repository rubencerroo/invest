#include "cov.h"
#include "stats.h"
#include "../core/log.h"

#include <math.h>
#include <string.h>

/* Alinea N series por fecha y devuelve la matriz de retornos [obs][n].
 * Sólo se quedan las fechas en las que TODAS tienen dato: mezclar fechas
 * distintas entre activos inventa correlaciones que no existen. */
static Err align_returns(Arena *a, const RetSeries *s, size_t n,
                         double **out, size_t *obs)
{
    *out = NULL; *obs = 0;
    if (n == 0) return ERR_ARG;

    /* La serie más corta acota el número máximo de fechas comunes. */
    size_t cap = s[0].n;
    for (size_t i = 1; i < n; i++) if (s[i].n < cap) cap = s[i].n;
    if (cap < 2) return err_setf(ERR_DATA, "series demasiado cortas");

    double *m = ARENA_ARR(a, double, cap * n);
    if (!m) return ERR_MEM;

    size_t *idx = ARENA_ARR(a, size_t, n);
    if (!idx) return ERR_MEM;
    for (size_t i = 0; i < n; i++) idx[i] = 1;   /* r[0] siempre es NaN */

    size_t k = 0;
    for (;;) {
        /* Fecha máxima entre los cursores: el candidato a fecha común. */
        Date target = 0;
        bool done = false;
        for (size_t i = 0; i < n; i++) {
            if (idx[i] >= s[i].n) { done = true; break; }
            if (s[i].d[idx[i]] > target) target = s[i].d[idx[i]];
        }
        if (done) break;

        bool all = true;
        for (size_t i = 0; i < n; i++) {
            while (idx[i] < s[i].n && s[i].d[idx[i]] < target) idx[i]++;
            if (idx[i] >= s[i].n) { all = false; done = true; break; }
            if (s[i].d[idx[i]] != target) all = false;
        }
        if (done) break;

        if (all) {
            bool ok = true;
            for (size_t i = 0; i < n; i++)
                if (IS_NA(s[i].r[idx[i]])) { ok = false; break; }
            if (ok && k < cap) {
                for (size_t i = 0; i < n; i++) m[k * n + i] = s[i].r[idx[i]];
                k++;
            }
            for (size_t i = 0; i < n; i++) idx[i]++;
        }
    }

    if (k < 60) return err_setf(ERR_DATA,
        "solo %zu fechas comunes entre los %zu activos: insuficiente para una covarianza",
        k, n);
    *out = m;
    *obs = k;
    return OK;
}

/* Intensidad de shrinkage de Ledoit-Wolf hacia correlación media constante.
 * Referencia: Ledoit & Wolf (2004), "Honey, I Shrunk the Sample Covariance
 * Matrix". La fórmula cerrada evita tener que elegir delta a ojo. */
static double ledoit_wolf_delta(const double *r, size_t obs, size_t n,
                                const double *S, const double *F)
{
    double T = (double)obs;

    /* pi: suma de las varianzas asintóticas de los elementos muestrales. */
    double pi = 0.0;
    for (size_t i = 0; i < n; i++) {
        for (size_t j = 0; j < n; j++) {
            double acc = 0.0;
            double sij = S[i * n + j];
            for (size_t t = 0; t < obs; t++) {
                double d = r[t * n + i] * r[t * n + j] - sij;
                acc += d * d;
            }
            pi += acc / T;
        }
    }

    /* gamma: distancia al objetivo. */
    double gamma = 0.0;
    for (size_t i = 0; i < n * n; i++) {
        double d = F[i] - S[i];
        gamma += d * d;
    }
    if (gamma <= 0) return 0.0;

    /* Se ignora el termino rho (cruzado): la aproximacion pi/gamma es la
     * variante habitual y basta para lo que hacemos aqui. */
    double kappa = pi / gamma;
    double delta = kappa / T;
    if (delta < 0) delta = 0;
    if (delta > 1) delta = 1;
    return delta;
}

Err cov_build(Arena *a, const RetSeries *series, size_t n, bool shrink,
              size_t lookback, CovMatrix *out)
{
    memset(out, 0, sizeof *out);
    if (n == 0) return ERR_ARG;

    double *r = NULL;
    size_t obs = 0;
    TRY(align_returns(a, series, n, &r, &obs));

    out->obs_available = obs;
    /* Quedarse con las observaciones MÁS RECIENTES, no con las primeras. */
    if (lookback > 0 && obs > lookback) {
        r += (obs - lookback) * n;
        obs = lookback;
    }

    double *S = ARENA_ARR(a, double, n * n);
    double *mu = ARENA_ARR(a, double, n);
    if (!S || !mu) return ERR_MEM;

    for (size_t i = 0; i < n; i++) {
        double acc = 0;
        for (size_t t = 0; t < obs; t++) acc += r[t * n + i];
        mu[i] = acc / (double)obs;
    }
    /* Centrar en la media antes de calcular los productos cruzados. */
    for (size_t t = 0; t < obs; t++)
        for (size_t i = 0; i < n; i++) r[t * n + i] -= mu[i];

    for (size_t i = 0; i < n; i++) {
        for (size_t j = i; j < n; j++) {
            double acc = 0;
            for (size_t t = 0; t < obs; t++) acc += r[t * n + i] * r[t * n + j];
            double v = acc / (double)(obs - 1);
            S[i * n + j] = v;
            S[j * n + i] = v;
        }
    }

    double delta = 0.0;
    if (shrink && n > 1) {
        /* Objetivo: misma varianza, correlación igual a la media de todas. */
        double *F = ARENA_ARR(a, double, n * n);
        if (!F) return ERR_MEM;

        double rbar = 0;
        size_t pairs = 0;
        for (size_t i = 0; i < n; i++)
            for (size_t j = i + 1; j < n; j++) {
                double den = sqrt(S[i * n + i] * S[j * n + j]);
                if (den > 0) { rbar += S[i * n + j] / den; pairs++; }
            }
        rbar = pairs ? rbar / (double)pairs : 0.0;

        for (size_t i = 0; i < n; i++)
            for (size_t j = 0; j < n; j++)
                F[i * n + j] = (i == j) ? S[i * n + i]
                                        : rbar * sqrt(S[i * n + i] * S[j * n + j]);

        delta = ledoit_wolf_delta(r, obs, n, S, F);
        for (size_t i = 0; i < n * n; i++)
            S[i] = delta * F[i] + (1.0 - delta) * S[i];

        LOG_D("Ledoit-Wolf: delta=%.3f, correlacion media=%.3f, obs=%zu", delta, rbar, obs);
    }

    /* Anualizar: la covarianza diaria escala linealmente con el tiempo. */
    for (size_t i = 0; i < n * n; i++) S[i] *= (double)TRADING_DAYS;

    double *vol = ARENA_ARR(a, double, n);
    if (!vol) return ERR_MEM;
    for (size_t i = 0; i < n; i++) {
        double v = S[i * n + i];
        vol[i] = v > 0 ? sqrt(v) : 0.0;
    }

    out->n = n;
    out->m = S;
    out->vol = vol;
    out->shrinkage = delta;
    out->obs = obs;
    return OK;
}

double cov_corr(const CovMatrix *c, size_t i, size_t j)
{
    double den = c->vol[i] * c->vol[j];
    if (den <= 0) return NA;
    return cov_at(c, i, j) / den;
}

double cov_portfolio_vol(const CovMatrix *c, const double *w)
{
    double acc = 0;
    for (size_t i = 0; i < c->n; i++)
        for (size_t j = 0; j < c->n; j++)
            acc += w[i] * w[j] * cov_at(c, i, j);
    return acc > 0 ? sqrt(acc) : 0.0;
}

Err cov_risk_decomp(Arena *a, const CovMatrix *c, const double *w, RiskDecomp *out)
{
    memset(out, 0, sizeof *out);
    size_t n = c->n;

    out->mcr = ARENA_ARR(a, double, n);
    out->ctr = ARENA_ARR(a, double, n);
    out->pct = ARENA_ARR(a, double, n);
    if (!out->mcr || !out->ctr || !out->pct) return ERR_MEM;

    double sp = cov_portfolio_vol(c, w);
    out->port_vol = sp;
    if (sp <= 0) return err_setf(ERR_MATH, "volatilidad de cartera nula o negativa");

    for (size_t i = 0; i < n; i++) {
        double sw = 0;
        for (size_t j = 0; j < n; j++) sw += cov_at(c, i, j) * w[j];
        out->mcr[i] = sw / sp;                  /* d(sigma_p)/d(w_i) */
        out->ctr[i] = w[i] * out->mcr[i];
        out->pct[i] = out->ctr[i] / sp;
    }

    /* Ratio de diversificación (Choueifaty): 1 significa que no diversificas
     * nada, todo se mueve junto. */
    double wsig = 0, w2 = 0;
    for (size_t i = 0; i < n; i++) {
        wsig += w[i] * c->vol[i];
        w2 += w[i] * w[i];
    }
    out->diversification_ratio = sp > 0 ? wsig / sp : NA;
    out->effective_n = w2 > 0 ? 1.0 / w2 : NA;

    /* Escenario de estrés: las correlaciones suben hacia 1 exactamente en las
     * crisis, que es cuando importan. Toda covarianza histórica subestima el
     * riesgo de cola, así que se muestra también con todo correlacionado a 0,8. */
    double stressed = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++) {
            double rho = (i == j) ? 1.0 : 0.8;
            stressed += w[i] * w[j] * rho * c->vol[i] * c->vol[j];
        }
    out->vol_if_stressed = stressed > 0 ? sqrt(stressed) : NA;
    return OK;
}

bool cov_is_psd(Arena *a, const CovMatrix *c)
{
    size_t n = c->n;
    size_t mark = arena_mark(a);
    double *L = ARENA_ARR(a, double, n * n);
    if (!L) { arena_release(a, mark); return false; }

    bool ok = true;
    for (size_t i = 0; i < n && ok; i++) {
        for (size_t j = 0; j <= i; j++) {
            double s = cov_at(c, i, j);
            for (size_t k = 0; k < j; k++) s -= L[i * n + k] * L[j * n + k];
            if (i == j) {
                if (s < -1e-12) { ok = false; break; }
                L[i * n + j] = sqrt(s > 0 ? s : 0);
            } else {
                L[i * n + j] = (L[j * n + j] > 0) ? s / L[j * n + j] : 0.0;
            }
        }
    }
    arena_release(a, mark);
    return ok;
}
