/* factor.h — score multifactor cross-sectional.
 *
 * Tres decisiones que vienen de research/02 y research/04, y que son las que
 * hacen que esto no sea un ranking arbitrario:
 *
 * 1. NORMALIZACIÓN POR PERCENTIL DENTRO DEL SECTOR. Un EV/EBIT de 8 es caro en
 *    un banco y barato en software. Comparar en bruto produce una cartera que
 *    sólo compra el sector más castigado del momento.
 *
 * 2. SCORE INTEGRADO, no mezcla de carteras. Se busca la acción razonablemente
 *    buena en varias dimensiones, no la extrema en una. La evidencia favorece
 *    claramente esto frente a sumar una cartera value y otra momentum.
 *
 * 3. PESOS FIJADOS A PRIORI, nunca optimizados contra el backtest. Optimizarlos
 *    es la forma número uno en que estos sistemas se autoengañan. */
#ifndef INVEST_FACTOR_H
#define INVEST_FACTOR_H

#include <stdbool.h>
#include <stddef.h>
#include "../analytics/fundamentals.h"
#include "../analytics/risk.h"
#include "../analytics/scores.h"
#include "../analytics/valuation.h"
#include "../data/sectors.h"

/* Métricas crudas de un candidato, antes de normalizar. */
typedef struct {
    char    ticker[24];
    char    name[128];
    int64_t instrument_id;
    Sector  sector;

    double  price, market_cap, enterprise_value, dollar_volume;
    Date    last_price_date, last_filed;
    int     years_history;

    /* Value (menor es mejor, se invierte al normalizar) */
    double ev_ebit, ev_fcf, ev_sales, pb;
    double fcf_yield, earnings_yield, shareholder_yield;
    /* Quality */
    double roic, gross_profitability, fcf_margin, oper_margin;
    double accruals, net_debt_ebitda, interest_coverage, margin_stability;
    int    f_score;
    /* Momentum */
    double mom_12_1, mom_6_1, from_52w_high;
    /* Low-vol */
    double volatility, beta, max_drawdown_3y;
    /* Growth */
    double revenue_cagr_5, fcf_cagr_5, growth_consistency;
    /* Banderas */
    double m_score, altman_z, dilution_1y;
    bool   has_price, has_fundamentals;
} Candidate;

/* Sub-scores y score final, todos en percentil [0,1] dentro del sector. */
typedef struct {
    double value, quality, momentum, lowvol, growth;
    double composite;         /* 0..1 */
    int    rank;              /* 1 = mejor del universo */
    int    percentile;        /* 0..100, para leerlo de un vistazo */

    /* Vetos: el score alto no basta. */
    bool   veto_quality;      /* calidad en el decil bajo -> trampa de valor */
    bool   veto_momentum;     /* momentum en el decil bajo -> no comprar aún */
    bool   flag_accounting;   /* M-Score disparado */
    bool   flag_dilution;
    bool   eligible;
} FactorScore;

/* Pesos de los sub-scores. Suman 1. Ver research/04 §3.2. */
typedef struct {
    double value, quality, momentum, lowvol, growth;
    double veto_quality_below;    /* percentil por debajo del cual se veta */
    double veto_momentum_below;
    double min_components;        /* fracción mínima de métricas disponibles */
} FactorWeights;

void factor_default_weights(FactorWeights *w);

/* Puntúa todo el conjunto a la vez: es cross-sectional, no tiene sentido
 * puntuar una acción aislada. Ordena `out` por score descendente. */
Err factor_score_all(Arena *a, const Candidate *c, size_t n,
                     const FactorWeights *w, FactorScore *out);

/* Nombre legible del percentil, para los informes. */
const char *factor_label(double percentile);

#endif
