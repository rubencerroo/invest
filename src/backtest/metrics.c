#include "metrics.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "../core/vec.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Serie de rentabilidades diarias a partir de la curva de capital. */
static Err curve_returns(Arena *a, const EquityCurve *eq, double **out, size_t *n)
{
    if (eq->n < 2) return err_setf(ERR_DATA, "curva demasiado corta");
    double *r = ARENA_ARR(a, double, eq->n);
    if (!r) return ERR_MEM;
    size_t k = 0;
    for (size_t i = 1; i < eq->n; i++) {
        if (eq->equity[i - 1] <= 0) continue;
        r[k++] = eq->equity[i] / eq->equity[i - 1] - 1.0;
    }
    *out = r;
    *n = k;
    return OK;
}

Err bt_perf_stats(Arena *a, const EquityCurve *eq, double rf_annual, PerfStats *out)
{
    memset(out, 0, sizeof *out);
    if (!eq || eq->n < 2) return err_setf(ERR_DATA, "curva vacia");

    double *r = NULL;
    size_t nr = 0;
    TRY(curve_returns(a, eq, &r, &nr));
    if (nr < 2) return err_setf(ERR_DATA, "sin rentabilidades");

    double v0 = eq->equity[0], v1 = eq->equity[eq->n - 1];
    double years = (double)date_diff_days(eq->d[eq->n - 1], eq->d[0]) / 365.25;
    if (years <= 0) return err_setf(ERR_DATA, "periodo nulo");

    out->n_years = (size_t)llround(years);
    out->final_multiple = (v0 > 0) ? v1 / v0 : NA;
    out->cagr = (v0 > 0 && v1 > 0) ? pow(v1 / v0, 1.0 / years) - 1.0 : NA;

    double sd = nan_stdev(r, nr);
    out->volatility = IS_NA(sd) ? NA : sd * sqrt((double)TRADING_DAYS);
    out->sharpe = (!IS_NA(out->cagr) && out->volatility > 0)
                ? (out->cagr - rf_annual) / out->volatility : NA;

    /* Sortino: sólo penaliza la volatilidad a la baja. */
    double t = rf_annual / TRADING_DAYS;
    double acc = 0;
    for (size_t i = 0; i < nr; i++) {
        if (r[i] >= t) continue;
        double d = r[i] - t;
        acc += d * d;
    }
    double dd = sqrt(acc / (double)nr) * sqrt((double)TRADING_DAYS);
    out->sortino = (dd > 0 && !IS_NA(out->cagr)) ? (out->cagr - rf_annual) / dd : NA;

    /* Drawdown máximo, su duración y si llegó a recuperarse. Para un inversor
     * a 10 años, esto predice el abandono mejor que la volatilidad. */
    double peak = eq->equity[0], worst = 0;
    size_t peak_i = 0, worst_peak_i = 0, worst_trough_i = 0;
    for (size_t i = 1; i < eq->n; i++) {
        if (eq->equity[i] > peak) { peak = eq->equity[i]; peak_i = i; continue; }
        double d = eq->equity[i] / peak - 1.0;
        if (d < worst) { worst = d; worst_peak_i = peak_i; worst_trough_i = i; }
    }
    out->max_dd = worst;
    out->max_dd_days = date_diff_days(eq->d[worst_trough_i], eq->d[worst_peak_i]);
    for (size_t i = worst_trough_i + 1; i < eq->n; i++)
        if (eq->equity[i] >= eq->equity[worst_peak_i]) {
            out->recovered = true;
            out->recovery_days = date_diff_days(eq->d[i], eq->d[worst_trough_i]);
            break;
        }
    out->calmar = (!IS_NA(out->cagr) && worst < 0) ? out->cagr / fabs(worst) : NA;

    /* Asimetría y curtosis: entran en el Deflated Sharpe porque los retornos
     * financieros no son normales y el Sharpe supone que sí. */
    double mu = nan_mean(r, nr);
    double s2 = 0, s3 = 0, s4 = 0;
    for (size_t i = 0; i < nr; i++) {
        double d = r[i] - mu;
        s2 += d * d; s3 += d * d * d; s4 += d * d * d * d;
    }
    s2 /= (double)nr; s3 /= (double)nr; s4 /= (double)nr;
    out->skew = (s2 > 0) ? s3 / pow(s2, 1.5) : 0;
    out->kurtosis = (s2 > 0) ? s4 / (s2 * s2) : 3.0;

    size_t pos = 0, tot = 0;
    for (size_t i = 0; i < nr; i++) { tot++; if (r[i] > 0) pos++; }
    out->pct_positive_months = tot ? (double)pos / (double)tot : NA;

    YearReturn *yr = NULL;
    size_t ny = 0;
    if (bt_yearly_returns(a, eq, &yr, &ny) == OK && ny) {
        out->best_year = yr[0].ret;
        out->worst_year = yr[0].ret;
        for (size_t i = 1; i < ny; i++) {
            if (yr[i].ret > out->best_year) out->best_year = yr[i].ret;
            if (yr[i].ret < out->worst_year) out->worst_year = yr[i].ret;
        }
    }
    return OK;
}

Err bt_yearly_returns(Arena *a, const EquityCurve *eq, YearReturn **out, size_t *n)
{
    *out = NULL; *n = 0;
    if (!eq || eq->n < 2) return ERR_DATA;

    VEC(YearReturn) v;
    vec_init(&v);

    int cur_year = date_year(eq->d[0]);
    double start = eq->equity[0];
    for (size_t i = 1; i < eq->n; i++) {
        int y = date_year(eq->d[i]);
        bool last = (i == eq->n - 1);
        if (y != cur_year || last) {
            double end = last ? eq->equity[i] : eq->equity[i - 1];
            YearReturn yr = { cur_year, (start > 0) ? end / start - 1.0 : NA };
            if (!vec_push(&v, yr)) { vec_free(&v); return ERR_MEM; }
            cur_year = y;
            start = eq->equity[i];
        }
    }

    size_t k = v.len;
    if (k) {
        YearReturn *dst = ARENA_ARR(a, YearReturn, k);
        if (!dst) { vec_free(&v); return ERR_MEM; }
        memcpy(dst, v.data, k * sizeof(YearReturn));
        *out = dst;
        *n = k;
    }
    vec_free(&v);
    return OK;
}

Err bt_relative_stats(Arena *a, const EquityCurve *s, const EquityCurve *b,
                      RelativeStats *out)
{
    memset(out, 0, sizeof *out);
    out->excess_cagr = out->tracking_error = out->information_ratio = NA;
    out->beta = out->alpha_annual = out->up_capture = out->down_capture = NA;
    if (!s || !b || s->n < 2 || b->n < 2) return ERR_DATA;

    /* Alinear por fecha: comparar curvas con calendarios distintos produce un
     * tracking error inventado. */
    size_t cap = s->n < b->n ? s->n : b->n;
    double *rs = ARENA_ARR(a, double, cap);
    double *rb = ARENA_ARR(a, double, cap);
    if (!rs || !rb) return ERR_MEM;

    size_t i = 1, j = 1, k = 0;
    double s_first = 0, s_last = 0, b_first = 0, b_last = 0;
    Date d_first = 0, d_last = 0;
    while (i < s->n && j < b->n) {
        if (s->d[i] < b->d[j]) { i++; continue; }
        if (s->d[i] > b->d[j]) { j++; continue; }
        if (s->equity[i - 1] > 0 && b->equity[j - 1] > 0) {
            rs[k] = s->equity[i] / s->equity[i - 1] - 1.0;
            rb[k] = b->equity[j] / b->equity[j - 1] - 1.0;
            if (k == 0) { s_first = s->equity[i]; b_first = b->equity[j]; d_first = s->d[i]; }
            s_last = s->equity[i]; b_last = b->equity[j]; d_last = s->d[i];
            k++;
        }
        i++; j++;
    }
    if (k < 30) return err_setf(ERR_DATA, "solo %zu fechas comunes con el benchmark", k);
    out->n_common = k;

    double years = (double)date_diff_days(d_last, d_first) / 365.25;
    if (years <= 0) return ERR_DATA;
    double cs = pow(s_last / s_first, 1.0 / years) - 1.0;
    double cb = pow(b_last / b_first, 1.0 / years) - 1.0;
    out->excess_cagr = cs - cb;

    double *diff = ARENA_ARR(a, double, k);
    if (!diff) return ERR_MEM;
    for (size_t x = 0; x < k; x++) diff[x] = rs[x] - rb[x];
    double te = nan_stdev(diff, k);
    out->tracking_error = IS_NA(te) ? NA : te * sqrt((double)TRADING_DAYS);
    out->information_ratio = (out->tracking_error > 0)
        ? out->excess_cagr / out->tracking_error : NA;

    double ms = nan_mean(rs, k), mb = nan_mean(rb, k);
    double sxx = 0, sxy = 0;
    for (size_t x = 0; x < k; x++) {
        double dx = rb[x] - mb, dy = rs[x] - ms;
        sxx += dx * dx; sxy += dx * dy;
    }
    out->beta = (sxx > 0) ? sxy / sxx : NA;
    if (!IS_NA(out->beta)) out->alpha_annual = cs - out->beta * cb;

    /* Captura: cuánto sube la estrategia cuando el mercado sube, y cuánto cae
     * cuando cae. Lo ideal es mucho de lo primero y poco de lo segundo. */
    double up_s = 0, up_b = 0, dn_s = 0, dn_b = 0;
    for (size_t x = 0; x < k; x++) {
        if (rb[x] > 0) { up_s += rs[x]; up_b += rb[x]; }
        else if (rb[x] < 0) { dn_s += rs[x]; dn_b += rb[x]; }
    }
    out->up_capture = (up_b != 0) ? up_s / up_b : NA;
    out->down_capture = (dn_b != 0) ? dn_s / dn_b : NA;
    return OK;
}

/* --------------------------------------------------- Deflated Sharpe --- */

static double norm_cdf(double x)
{
    return 0.5 * erfc(-x / sqrt(2.0));
}

static double norm_ppf(double p)
{
    /* Aproximación de Acklam, suficiente para lo que necesitamos aquí. */
    if (p <= 0) return -40;
    if (p >= 1) return 40;
    static const double a[6] = { -3.969683028665376e+01, 2.209460984245205e+02,
        -2.759285104469687e+02, 1.383577518672690e+02, -3.066479806614716e+01,
        2.506628277459239e+00 };
    static const double b[5] = { -5.447609879822406e+01, 1.615858368580409e+02,
        -1.556989798598866e+02, 6.680131188771972e+01, -1.328068155288572e+01 };
    static const double c[6] = { -7.784894002430293e-03, -3.223964580411365e-01,
        -2.400758277161838e+00, -2.549732539343734e+00, 4.374664141464968e+00,
        2.938163982698783e+00 };
    static const double dd[4] = { 7.784695709041462e-03, 3.224671290700398e-01,
        2.445134137142996e+00, 3.754408661907416e+00 };
    double pl = 0.02425, q, r;
    if (p < pl) {
        q = sqrt(-2 * log(p));
        return (((((c[0]*q+c[1])*q+c[2])*q+c[3])*q+c[4])*q+c[5]) /
               ((((dd[0]*q+dd[1])*q+dd[2])*q+dd[3])*q+1);
    }
    if (p > 1 - pl) {
        q = sqrt(-2 * log(1 - p));
        return -(((((c[0]*q+c[1])*q+c[2])*q+c[3])*q+c[4])*q+c[5]) /
                ((((dd[0]*q+dd[1])*q+dd[2])*q+dd[3])*q+1);
    }
    q = p - 0.5; r = q * q;
    return (((((a[0]*r+a[1])*r+a[2])*r+a[3])*r+a[4])*r+a[5])*q /
           (((((b[0]*r+b[1])*r+b[2])*r+b[3])*r+b[4])*r+1);
}

double bt_deflated_sharpe(double sharpe, size_t n_obs, size_t n_trials,
                          double skew, double kurt)
{
    if (IS_NA(sharpe) || n_obs < 30) return NA;
    if (n_trials < 1) n_trials = 1;

    /* Sharpe esperado por puro azar habiendo probado n_trials veces.
     * Con una sola prueba es 0; con 100, deja de ser despreciable. */
    double N = (double)n_trials;
    double emc = 0.5772156649;            /* Euler-Mascheroni */
    double expected_max = 0.0;
    if (n_trials > 1) {
        double z1 = norm_ppf(1.0 - 1.0 / N);
        double z2 = norm_ppf(1.0 - 1.0 / (N * exp(1.0)));
        expected_max = (1.0 - emc) * z1 + emc * z2;
    }

    /* Error estándar del Sharpe corregido por asimetría y curtosis: los
     * retornos financieros no son normales y suponerlo infla la confianza. */
    double T = (double)n_obs;
    double var = (1.0 - skew * sharpe + (kurt - 1.0) / 4.0 * sharpe * sharpe) / (T - 1.0);
    if (var <= 0) return NA;

    double z = (sharpe - expected_max) / sqrt(var);
    return norm_cdf(z);
}

/* ------------------------------------------------------- contador ------- */

Err bt_trial_count_increment(Db *db, int *out_total)
{
    char buf[32];
    int n = 0;
    if (db_meta_get(db, "backtest_trials", buf, sizeof buf) == OK) n = atoi(buf);
    n++;
    snprintf(buf, sizeof buf, "%d", n);
    if (out_total) *out_total = n;
    return db_meta_set(db, "backtest_trials", buf);
}

Err bt_verdict_save(Db *db, const BacktestVerdict *v)
{
    char buf[64];
    snprintf(buf, sizeof buf, "%.6f", v->excess_cagr);
    TRY(db_meta_set(db, "bt_excess_cagr", buf));
    snprintf(buf, sizeof buf, "%.6f", v->information_ratio);
    TRY(db_meta_set(db, "bt_information_ratio", buf));
    snprintf(buf, sizeof buf, "%.6f", v->deflated_sharpe);
    TRY(db_meta_set(db, "bt_deflated_sharpe", buf));
    snprintf(buf, sizeof buf, "%d", v->trials);
    return db_meta_set(db, "bt_trials_at_verdict", buf);
}

void bt_verdict_load(Db *db, BacktestVerdict *out)
{
    memset(out, 0, sizeof *out);
    out->excess_cagr = out->information_ratio = out->deflated_sharpe = NA;
    char buf[64];
    if (db_meta_get(db, "bt_excess_cagr", buf, sizeof buf) != OK) return;
    out->excess_cagr = atof(buf);
    if (db_meta_get(db, "bt_information_ratio", buf, sizeof buf) == OK)
        out->information_ratio = atof(buf);
    if (db_meta_get(db, "bt_deflated_sharpe", buf, sizeof buf) == OK)
        out->deflated_sharpe = atof(buf);
    if (db_meta_get(db, "bt_trials_at_verdict", buf, sizeof buf) == OK)
        out->trials = atoi(buf);
    out->valid = true;
}

int bt_trial_count(Db *db)
{
    char buf[32];
    if (db_meta_get(db, "backtest_trials", buf, sizeof buf) != OK) return 0;
    return atoi(buf);
}
