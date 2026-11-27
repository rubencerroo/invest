/* risk.h — métricas de riesgo y de precio.
 *
 * Regla que atraviesa todo el fichero: se calcula SIEMPRE sobre precio
 * ajustado por dividendos y splits. Con precio sin ajustar, el momentum de
 * cualquier empresa que reparta dividendo sale sistemáticamente bajo y la
 * volatilidad se infla en cada fecha de corte. Es un error silencioso. */
#ifndef INVEST_RISK_H
#define INVEST_RISK_H

#include <stdbool.h>
#include <stddef.h>
#include "../core/mem.h"
#include "../data/db.h"

#define TRADING_DAYS 252

/* Serie de rentabilidades diarias alineada por fecha. */
typedef struct {
    Date   *d;
    double *r;        /* rentabilidad simple del dia */
    double *px;       /* precio ajustado */
    size_t  n;
} RetSeries;

/* Construye la serie desde las barras. Usa adj_close; si no está, cae a close
 * y lo advierte al llamante con `adjusted = false`. */
Err ret_build(Arena *a, const Bar *bars, size_t nbars, RetSeries *out, bool *adjusted);

/* Volatilidad anualizada de los últimos `window` días (0 = toda la serie). */
double risk_volatility(const RetSeries *s, size_t window);
/* EWMA (RiskMetrics, lambda 0.94 por defecto): reacciona antes a los cambios
 * de régimen que la desviación típica simple. */
double risk_volatility_ewma(const RetSeries *s, double lambda);
/* Desviación a la baja: sólo los días peores que `target`. Alimenta el Sortino. */
double risk_downside_dev(const RetSeries *s, double target_annual);

/* Beta contra un índice. Las series se alinean por fecha internamente.
 * `adjusted` aplica la corrección de Blume (las betas revierten a 1). */
double risk_beta(const RetSeries *s, const RetSeries *bench, bool blume_adjusted);
double risk_correlation(const RetSeries *a, const RetSeries *b);

/* Máximo descenso desde máximos y su duración en días naturales. */
typedef struct {
    double max_dd;        /* negativo, p.ej. -0.35 */
    Date   peak, trough;
    int    duration_days;
    bool   recovered;
    int    recovery_days;
} Drawdown;

void risk_max_drawdown(const RetSeries *s, Drawdown *out);

/* VaR y CVaR históricos a `conf` (0.95 = percentil 5). Devueltos en positivo
 * como magnitud de pérdida diaria. El CVaR es preferible: el VaR no dice nada
 * de lo que pasa una vez lo cruzas. */
typedef struct {
    double var_daily, cvar_daily;
    double var_annual, cvar_annual;   /* escalado por raiz(252), aproximado */
} ValueAtRisk;

Err risk_var(Arena *a, const RetSeries *s, double conf, ValueAtRisk *out);

/* Momentum 12-1: rentabilidad de los últimos 12 meses EXCLUYENDO el último,
 * que tiende a revertir (Jegadeesh & Titman 1993). */
double risk_momentum_12_1(const RetSeries *s);
double risk_return_window(const RetSeries *s, int days_back, int skip_recent);
/* Distancia al máximo de 52 semanas, en tanto por uno (0 = en máximos). */
double risk_from_52w_high(const RetSeries *s);

/* Ratios ajustados por riesgo sobre la propia serie. */
double risk_sharpe(const RetSeries *s, double rf_annual);
double risk_sortino(const RetSeries *s, double rf_annual);

/* Volumen medio en euros/dólares de los últimos `window` días: es el filtro de
 * liquidez que evita proponer algo que no puedes comprar ni vender. */
double risk_avg_dollar_volume(const Bar *bars, size_t n, size_t window);

#endif
