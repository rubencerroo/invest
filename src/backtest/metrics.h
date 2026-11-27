/* metrics.h — métricas de un backtest, incluidas las incómodas.
 *
 * La métrica más importante de este fichero es el DEFLATED SHARPE RATIO. Con
 * 1.100 activos y 20 años, probando 200 variantes de parámetros aparecen por
 * puro azar varias con Sharpe > 1,5. El Sharpe desnudo no distingue un
 * descubrimiento de una casualidad; el deflated sí, porque penaliza por el
 * número de configuraciones probadas.
 *
 * Por eso el sistema CUENTA cuántos backtests has lanzado y lo guarda en la
 * base de datos. Es incómodo a propósito. */
#ifndef INVEST_BT_METRICS_H
#define INVEST_BT_METRICS_H

#include "../analytics/risk.h"
#include "../data/db.h"

typedef struct {
    Date   *d;
    double *equity;
    size_t  n;
} EquityCurve;

typedef struct {
    double cagr, volatility, sharpe, sortino, calmar;
    double max_dd;
    int    max_dd_days, recovery_days;
    bool   recovered;
    double best_year, worst_year;
    double pct_positive_months;
    double skew, kurtosis;
    size_t n_years;
    double final_multiple;      /* cuántas veces el capital inicial */
} PerfStats;

Err bt_perf_stats(Arena *a, const EquityCurve *eq, double rf_annual, PerfStats *out);

/* Rentabilidad por año natural, para ver los años malos en vez de esconderlos
 * detrás de una media. */
typedef struct { int year; double ret; } YearReturn;
Err bt_yearly_returns(Arena *a, const EquityCurve *eq, YearReturn **out, size_t *n);

/* Exceso sobre un benchmark: tracking error e information ratio, que es el
 * ratio que de verdad importa en una estrategia activa. */
typedef struct {
    double excess_cagr, tracking_error, information_ratio;
    double beta, alpha_annual;
    double up_capture, down_capture;
    size_t n_common;
} RelativeStats;

Err bt_relative_stats(Arena *a, const EquityCurve *strategy,
                      const EquityCurve *benchmark, RelativeStats *out);

/* --- Deflated Sharpe Ratio (Bailey & López de Prado, 2014) ---------------- */

/* Probabilidad de que el Sharpe observado sea real y no fruto de haber
 * probado `n_trials` configuraciones. Por debajo de 0,95 no hay evidencia.
 * `skew` y `kurt` corrigen por la no normalidad de los retornos. */
double bt_deflated_sharpe(double sharpe, size_t n_obs, size_t n_trials,
                          double skew, double kurt);

/* Contador persistente de backtests lanzados. Existe para que no puedas
 * engañarte sobre cuántas veces has mirado. */
Err bt_trial_count_increment(Db *db, int *out_total);

/* Veredicto del ultimo backtest, guardado en la base.
 *
 * Existe para que el motor de recomendaciones no tenga que AFIRMAR de memoria
 * si la estrategia bate al indice: la frase que lee el usuario sale del ultimo
 * backtest real, no de una cadena escrita a mano que envejece mal. */
typedef struct {
    double excess_cagr;      /* estrategia - indice */
    double information_ratio;
    double deflated_sharpe;  /* probabilidad de que el Sharpe no sea azar */
    int    trials;
    bool   valid;
} BacktestVerdict;

Err  bt_verdict_save(Db *db, const BacktestVerdict *v);
void bt_verdict_load(Db *db, BacktestVerdict *out);
int bt_trial_count(Db *db);

#endif
