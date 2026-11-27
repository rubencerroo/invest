#include "factor.h"
#include "../analytics/stats.h"
#include "../core/log.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

void factor_default_weights(FactorWeights *w)
{
    /* Estos pesos NO salen de optimizar un backtest: salen del argumento
     * teórico de research/02. Quality pesa más porque es el factor con menos
     * discusión en la literatura y el mejor complemento de value; momentum
     * pesa poco porque tiene mucha rotación y por tanto mucho coste fiscal. */
    w->value    = 0.25;
    w->quality  = 0.30;
    w->momentum = 0.15;
    w->lowvol   = 0.15;
    w->growth   = 0.15;

    w->veto_quality_below  = 0.30;
    w->veto_momentum_below = 0.10;
    w->min_components      = 0.5;
}

/* Una métrica dentro de un sub-score: dónde está en Candidate y en qué
 * dirección es "mejor". */
typedef struct {
    size_t off;
    bool   higher_is_better;
    const char *name;
} Metric;

#define M(field, hib) { offsetof(Candidate, field), (hib), #field }

static const Metric k_value[] = {
    M(ev_ebit, false), M(ev_fcf, false), M(ev_sales, false), M(pb, false),
    M(fcf_yield, true), M(earnings_yield, true), M(shareholder_yield, true),
};
static const Metric k_quality[] = {
    M(roic, true), M(gross_profitability, true), M(fcf_margin, true),
    M(oper_margin, true), M(accruals, false), M(net_debt_ebitda, false),
    M(interest_coverage, true), M(margin_stability, true),
};
static const Metric k_momentum[] = {
    M(mom_12_1, true), M(mom_6_1, true), M(from_52w_high, true),
};
static const Metric k_lowvol[] = {
    M(volatility, false), M(beta, false), M(max_drawdown_3y, true),
};
static const Metric k_growth[] = {
    M(revenue_cagr_5, true), M(fcf_cagr_5, true), M(growth_consistency, true),
};

#define NM(arr) (sizeof(arr) / sizeof(*(arr)))

static double get_metric(const Candidate *c, const Metric *m)
{
    return *(const double *)((const char *)c + m->off);
}

/* Percentil de x dentro de vals (sólo válidos). Empates promediados.
 * Se usa rango-percentil en vez de z-score porque es inmune a distribuciones
 * con colas salvajes, que es exactamente lo que son los múltiplos. */
static double pct_rank(double x, const double *vals, size_t n)
{
    if (IS_NA(x)) return NA;
    size_t below = 0, equal = 0, valid = 0;
    for (size_t i = 0; i < n; i++) {
        if (IS_NA(vals[i])) continue;
        valid++;
        if (vals[i] < x) below++;
        else if (vals[i] == x) equal++;
    }
    if (valid < 2) return NA;
    return ((double)below + 0.5 * (double)equal) / (double)valid;
}

/* Calcula un sub-score: media de los percentiles sectoriales de sus métricas. */
static void subscore(Arena *a, const Candidate *c, size_t n,
                     const Metric *metrics, size_t nm,
                     double min_frac, double *out)
{
    size_t mark = arena_mark(a);
    double *col = ARENA_ARR(a, double, n);
    double *acc = ARENA_ARR(a, double, n);
    int    *cnt = ARENA_ARR(a, int, n);
    if (!col || !acc || !cnt) { arena_release(a, mark); return; }

    for (size_t i = 0; i < n; i++) { acc[i] = 0; cnt[i] = 0; }

    for (size_t m = 0; m < nm; m++) {
        /* Para cada métrica se compara SÓLO contra el mismo sector. */
        for (Sector s = 0; s < SEC__COUNT; s++) {
            size_t k = 0;
            for (size_t i = 0; i < n; i++)
                if (c[i].sector == s) col[k++] = get_metric(&c[i], &metrics[m]);
            if (k < 3) continue;   /* menos de 3 comparables: no hay percentil */

            for (size_t i = 0; i < n; i++) {
                if (c[i].sector != s) continue;
                double v = get_metric(&c[i], &metrics[m]);
                double p = pct_rank(v, col, k);
                if (IS_NA(p)) continue;
                if (!metrics[m].higher_is_better) p = 1.0 - p;
                acc[i] += p;
                cnt[i]++;
            }
        }
    }

    for (size_t i = 0; i < n; i++) {
        /* Con muy pocas métricas disponibles el sub-score no es comparable con
         * el de otra empresa: mejor NaN que un número que finge equivalencia. */
        out[i] = ((double)cnt[i] >= min_frac * (double)nm && cnt[i] > 0)
               ? acc[i] / cnt[i] : NA;
    }
    arena_release(a, mark);
}

static int cmp_desc(const void *pa, const void *pb)
{
    const FactorScore *a = *(const FactorScore *const *)pa;
    const FactorScore *b = *(const FactorScore *const *)pb;
    double x = a->composite, y = b->composite;
    if (IS_NA(x) && IS_NA(y)) return 0;
    if (IS_NA(x)) return 1;
    if (IS_NA(y)) return -1;
    return (y > x) - (y < x);
}

Err factor_score_all(Arena *a, const Candidate *c, size_t n,
                     const FactorWeights *w, FactorScore *out)
{
    if (!c || !out || n == 0) return ERR_ARG;
    memset(out, 0, n * sizeof *out);

    size_t mark = arena_mark(a);
    double *sv = ARENA_ARR(a, double, n);
    double *sq = ARENA_ARR(a, double, n);
    double *sm = ARENA_ARR(a, double, n);
    double *sl = ARENA_ARR(a, double, n);
    double *sg = ARENA_ARR(a, double, n);
    if (!sv || !sq || !sm || !sl || !sg) { arena_release(a, mark); return ERR_MEM; }

    subscore(a, c, n, k_value,    NM(k_value),    w->min_components, sv);
    subscore(a, c, n, k_quality,  NM(k_quality),  w->min_components, sq);
    subscore(a, c, n, k_momentum, NM(k_momentum), w->min_components, sm);
    subscore(a, c, n, k_lowvol,   NM(k_lowvol),   w->min_components, sl);
    subscore(a, c, n, k_growth,   NM(k_growth),   w->min_components, sg);

    for (size_t i = 0; i < n; i++) {
        FactorScore *f = &out[i];
        f->value = sv[i]; f->quality = sq[i]; f->momentum = sm[i];
        f->lowvol = sl[i]; f->growth = sg[i];

        /* Media ponderada de los sub-scores disponibles, renormalizando el peso
         * de los que faltan: si a una empresa le falta el sub-score de
         * crecimiento, no se la penaliza como si valiera 0. */
        double acc = 0, wsum = 0;
        const double subs[5] = { sv[i], sq[i], sm[i], sl[i], sg[i] };
        const double wts[5]  = { w->value, w->quality, w->momentum, w->lowvol, w->growth };
        for (int k = 0; k < 5; k++) {
            if (IS_NA(subs[k])) continue;
            acc += wts[k] * subs[k];
            wsum += wts[k];
        }
        /* Con menos de la mitad del peso disponible, el score no es comparable. */
        f->composite = (wsum >= 0.5) ? acc / wsum : NA;

        /* Vetos. Un score alto no basta: el value sin calidad es una trampa. */
        f->veto_quality    = !IS_NA(sq[i]) && sq[i] < w->veto_quality_below;
        f->veto_momentum   = !IS_NA(sm[i]) && sm[i] < w->veto_momentum_below;
        f->flag_accounting = !IS_NA(c[i].m_score) && c[i].m_score > -1.78;
        f->flag_dilution   = !IS_NA(c[i].dilution_1y) && c[i].dilution_1y > 0.03;
        /* Sin sub-score de calidad no se puede aplicar el veto, y entonces una
         * empresa a la que le falten datos entraria por la puerta de atras
         * puntuando solo en value. La ausencia de calidad descalifica. */
        f->eligible = !IS_NA(f->composite) && !IS_NA(sq[i])
                    && !f->veto_quality && !f->veto_momentum;
    }

    /* Ranking por score descendente, sin reordenar el array del llamante. */
    FactorScore **ptrs = ARENA_ARR(a, FactorScore *, n);
    if (!ptrs) { arena_release(a, mark); return ERR_MEM; }
    for (size_t i = 0; i < n; i++) ptrs[i] = &out[i];
    qsort(ptrs, n, sizeof *ptrs, cmp_desc);

    size_t valid = 0;
    for (size_t i = 0; i < n; i++) if (!IS_NA(ptrs[i]->composite)) valid++;
    for (size_t i = 0; i < n; i++) {
        ptrs[i]->rank = (int)i + 1;
        ptrs[i]->percentile = (valid > 1 && !IS_NA(ptrs[i]->composite))
            ? (int)lround(100.0 * (1.0 - (double)i / (double)(valid - 1)))
            : 0;
    }

    arena_release(a, mark);
    return OK;
}

const char *factor_label(double p)
{
    if (IS_NA(p)) return "n/d ";
    if (p >= 0.90) return "muy alto";
    if (p >= 0.70) return "alto";
    if (p >= 0.30) return "medio";
    if (p >= 0.10) return "bajo";
    return "muy bajo";
}
