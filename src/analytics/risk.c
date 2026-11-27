#include "risk.h"
#include "stats.h"

#include <math.h>
#include <string.h>

Err ret_build(Arena *a, const Bar *bars, size_t nbars, RetSeries *out, bool *adjusted)
{
    memset(out, 0, sizeof *out);
    if (adjusted) *adjusted = true;
    if (nbars < 2) return err_setf(ERR_DATA, "serie de precios demasiado corta");

    out->d  = ARENA_ARR(a, Date, nbars);
    out->r  = ARENA_ARR(a, double, nbars);
    out->px = ARENA_ARR(a, double, nbars);
    if (!out->d || !out->r || !out->px) return ERR_MEM;

    size_t k = 0;
    for (size_t i = 0; i < nbars; i++) {
        double p = bars[i].adj_close;
        if (IS_NA(p) || p <= 0) {
            /* Sin precio ajustado el momentum de cualquier pagador de dividendo
             * sale sesgado a la baja. Se usa el cierre pero se avisa. */
            p = bars[i].close;
            if (adjusted) *adjusted = false;
        }
        if (IS_NA(p) || p <= 0) continue;
        out->d[k]  = bars[i].d;
        out->px[k] = p;
        out->r[k]  = (k == 0) ? NA : (p / out->px[k - 1] - 1.0);
        k++;
    }
    if (k < 2) return err_setf(ERR_DATA, "sin precios utilizables");
    out->n = k;
    return OK;
}

/* ------------------------------------------------------------ volatilidad --- */

double risk_volatility(const RetSeries *s, size_t window)
{
    if (!s || s->n < 3) return NA;
    size_t from = 1;                          /* r[0] es NaN por construcción */
    if (window > 0 && s->n > window) from = s->n - window;
    double sd = nan_stdev(s->r + from, s->n - from);
    return IS_NA(sd) ? NA : sd * sqrt((double)TRADING_DAYS);
}

double risk_volatility_ewma(const RetSeries *s, double lambda)
{
    if (!s || s->n < 30) return NA;
    if (lambda <= 0 || lambda >= 1) lambda = 0.94;

    /* Se arranca con la varianza de los primeros 30 días para no depender del
     * primer retorno, que sería un estimador pésimo. */
    double var = 0;
    size_t seed = s->n < 31 ? s->n : 31;
    size_t k = 0;
    for (size_t i = 1; i < seed; i++) {
        if (IS_NA(s->r[i])) continue;
        var += s->r[i] * s->r[i];
        k++;
    }
    if (k == 0) return NA;
    var /= (double)k;

    for (size_t i = seed; i < s->n; i++) {
        if (IS_NA(s->r[i])) continue;
        var = lambda * var + (1.0 - lambda) * s->r[i] * s->r[i];
    }
    return sqrt(var * TRADING_DAYS);
}

double risk_downside_dev(const RetSeries *s, double target_annual)
{
    if (!s || s->n < 3) return NA;
    double t = target_annual / TRADING_DAYS;
    double acc = 0;
    size_t k = 0;
    for (size_t i = 1; i < s->n; i++) {
        if (IS_NA(s->r[i])) continue;
        k++;
        if (s->r[i] >= t) continue;
        double d = s->r[i] - t;
        acc += d * d;
    }
    if (k < 2) return NA;
    /* Se divide entre TODAS las observaciones, no sólo las negativas: es la
     * definición de Sortino, y dividir sólo entre las malas exageraría. */
    return sqrt(acc / (double)k) * sqrt((double)TRADING_DAYS);
}

/* ----------------------------------------------------------- beta y corr --- */

/* Recorre dos series alineando por fecha. Devuelve el número de pares. */
static size_t walk_pairs(const RetSeries *a, const RetSeries *b,
                         double *sx, double *sy, double *sxx,
                         double *syy, double *sxy)
{
    *sx = *sy = *sxx = *syy = *sxy = 0;
    size_t i = 1, j = 1, k = 0;
    /* Dos pasadas: la primera para las medias, la segunda para los momentos. */
    double mx = 0, my = 0;
    while (i < a->n && j < b->n) {
        if (a->d[i] < b->d[j]) { i++; continue; }
        if (a->d[i] > b->d[j]) { j++; continue; }
        if (!IS_NA(a->r[i]) && !IS_NA(b->r[j])) { mx += a->r[i]; my += b->r[j]; k++; }
        i++; j++;
    }
    if (k < 20) return k;
    mx /= (double)k;
    my /= (double)k;

    i = j = 1;
    while (i < a->n && j < b->n) {
        if (a->d[i] < b->d[j]) { i++; continue; }
        if (a->d[i] > b->d[j]) { j++; continue; }
        if (!IS_NA(a->r[i]) && !IS_NA(b->r[j])) {
            double dx = a->r[i] - mx, dy = b->r[j] - my;
            *sxx += dx * dx; *syy += dy * dy; *sxy += dx * dy;
        }
        i++; j++;
    }
    *sx = mx; *sy = my;
    return k;
}

double risk_beta(const RetSeries *s, const RetSeries *bench, bool blume_adjusted)
{
    if (!s || !bench) return NA;
    double mx, my, sxx, syy, sxy;
    size_t k = walk_pairs(s, bench, &mx, &my, &sxx, &syy, &sxy);
    if (k < 20 || syy <= 0) return NA;
    double beta = sxy / syy;                  /* cov(activo,mercado)/var(mercado) */
    /* Blume: las betas estimadas revierten hacia 1; sin la corrección, la beta
     * de hoy es un mal predictor de la de mañana. */
    return blume_adjusted ? 0.67 * beta + 0.33 : beta;
}

double risk_correlation(const RetSeries *a, const RetSeries *b)
{
    if (!a || !b) return NA;
    double mx, my, sxx, syy, sxy;
    size_t k = walk_pairs(a, b, &mx, &my, &sxx, &syy, &sxy);
    if (k < 20 || sxx <= 0 || syy <= 0) return NA;
    return sxy / sqrt(sxx * syy);
}

/* ------------------------------------------------------------- drawdown --- */

void risk_max_drawdown(const RetSeries *s, Drawdown *out)
{
    memset(out, 0, sizeof *out);
    out->max_dd = NA;
    if (!s || s->n < 2) return;

    double peak = s->px[0];
    Date peak_d = s->d[0];
    double worst = 0;
    Date worst_peak = s->d[0], worst_trough = s->d[0];

    for (size_t i = 1; i < s->n; i++) {
        if (s->px[i] > peak) { peak = s->px[i]; peak_d = s->d[i]; continue; }
        double dd = s->px[i] / peak - 1.0;
        if (dd < worst) {
            worst = dd;
            worst_peak = peak_d;
            worst_trough = s->d[i];
        }
    }
    out->max_dd = worst;
    out->peak = worst_peak;
    out->trough = worst_trough;
    out->duration_days = date_diff_days(worst_trough, worst_peak);

    /* Cuánto tardó en recuperar el máximo anterior. Para un inversor a 10 años
     * esto predice el abandono de la estrategia mejor que la volatilidad. */
    double target = NA;
    for (size_t i = 0; i < s->n; i++)
        if (s->d[i] == worst_peak) { target = s->px[i]; break; }
    if (!IS_NA(target)) {
        for (size_t i = 0; i < s->n; i++) {
            if (s->d[i] <= worst_trough) continue;
            if (s->px[i] >= target) {
                out->recovered = true;
                out->recovery_days = date_diff_days(s->d[i], worst_trough);
                break;
            }
        }
    }
}

/* ------------------------------------------------------------ VaR / CVaR --- */

Err risk_var(Arena *a, const RetSeries *s, double conf, ValueAtRisk *out)
{
    memset(out, 0, sizeof *out);
    out->var_daily = out->cvar_daily = out->var_annual = out->cvar_annual = NA;
    if (!s || s->n < 60) return err_setf(ERR_DATA, "muestra insuficiente para VaR");
    if (conf <= 0.5 || conf >= 1.0) conf = 0.95;

    size_t mark = arena_mark(a);
    double *scratch = ARENA_ARR(a, double, s->n);
    if (!scratch) return ERR_MEM;

    /* VaR histórico: percentil empírico. Nada de asumir normalidad, que
     * subestima justo la cola que importa. */
    double q = nan_percentile(s->r + 1, s->n - 1, 1.0 - conf, scratch);
    if (IS_NA(q)) { arena_release(a, mark); return ERR_DATA; }

    double acc = 0;
    size_t k = 0;
    for (size_t i = 1; i < s->n; i++) {
        if (IS_NA(s->r[i]) || s->r[i] > q) continue;
        acc += s->r[i];
        k++;
    }
    arena_release(a, mark);

    out->var_daily  = -q;
    out->cvar_daily = k ? -(acc / (double)k) : -q;
    /* Escalado por raíz del tiempo: aproximación, ignora autocorrelación y
     * agrupamiento de volatilidad. Sirve para comparar, no como cifra fina. */
    out->var_annual  = out->var_daily  * sqrt((double)TRADING_DAYS);
    out->cvar_annual = out->cvar_daily * sqrt((double)TRADING_DAYS);
    return OK;
}

/* ------------------------------------------------------------- momentum --- */

double risk_return_window(const RetSeries *s, int days_back, int skip_recent)
{
    if (!s || s->n < 2) return NA;
    if (days_back <= skip_recent) return NA;

    long end_i = (long)s->n - 1 - skip_recent;
    long start_i = end_i - (days_back - skip_recent);
    if (start_i < 0 || end_i <= start_i) return NA;

    double p0 = s->px[start_i], p1 = s->px[end_i];
    if (IS_NA(p0) || IS_NA(p1) || p0 <= 0) return NA;
    return p1 / p0 - 1.0;
}

double risk_momentum_12_1(const RetSeries *s)
{
    /* 12 meses de sesiones (252) saltando el último mes (21): el mes reciente
     * revierte y contamina la señal si se incluye. */
    return risk_return_window(s, 252, 21);
}

double risk_from_52w_high(const RetSeries *s)
{
    if (!s || s->n < 2) return NA;
    size_t from = s->n > 252 ? s->n - 252 : 0;
    double hi = nan_max(s->px + from, s->n - from);
    double last = s->px[s->n - 1];
    if (IS_NA(hi) || hi <= 0 || IS_NA(last)) return NA;
    return last / hi - 1.0;                   /* 0 = en máximos, -0.3 = un 30% por debajo */
}

/* --------------------------------------------------------------- ratios --- */

static double annual_return(const RetSeries *s)
{
    if (!s || s->n < 2) return NA;
    double p0 = s->px[0], p1 = s->px[s->n - 1];
    if (IS_NA(p0) || p0 <= 0 || IS_NA(p1) || p1 <= 0) return NA;
    double years = (double)date_diff_days(s->d[s->n - 1], s->d[0]) / 365.25;
    if (years <= 0) return NA;
    return pow(p1 / p0, 1.0 / years) - 1.0;
}

double risk_sharpe(const RetSeries *s, double rf_annual)
{
    double r = annual_return(s), v = risk_volatility(s, 0);
    if (IS_NA(r) || IS_NA(v) || v <= 0) return NA;
    return (r - rf_annual) / v;
}

double risk_sortino(const RetSeries *s, double rf_annual)
{
    double r = annual_return(s), dd = risk_downside_dev(s, rf_annual);
    if (IS_NA(r) || IS_NA(dd) || dd <= 0) return NA;
    return (r - rf_annual) / dd;
}

double risk_avg_dollar_volume(const Bar *bars, size_t n, size_t window)
{
    if (!bars || n == 0) return NA;
    size_t from = (window > 0 && n > window) ? n - window : 0;
    double acc = 0;
    size_t k = 0;
    for (size_t i = from; i < n; i++) {
        if (bars[i].volume < 0 || IS_NA(bars[i].close)) continue;
        acc += (double)bars[i].volume * bars[i].close;
        k++;
    }
    return k ? acc / (double)k : NA;
}
