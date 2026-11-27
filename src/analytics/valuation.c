#include "valuation.h"
#include "stats.h"

#include <math.h>
#include <string.h>

static double sdiv(double num, double den)
{
    if (IS_NA(num) || IS_NA(den) || den == 0.0) return NA;
    return num / den;
}

/* Múltiplo sólo si el denominador es POSITIVO. Un PER de -14 con pérdidas no
 * es "barato", es un sinsentido que además envenena cualquier ranking. */
static double mult_pos(double num, double den)
{
    if (IS_NA(num) || IS_NA(den) || den <= 0.0) return NA;
    return num / den;
}

static double sum_opt(double a, double b)
{
    if (IS_NA(a) && IS_NA(b)) return NA;
    return (IS_NA(a) ? 0 : a) + (IS_NA(b) ? 0 : b);
}

void val_compute(const FinPeriod *p, const FinMetrics *m, double price, Valuation *out)
{
    memset(out, 0, sizeof *out);
    double *all = (double *)out;
    for (size_t i = 0; i < sizeof(Valuation) / sizeof(double); i++) all[i] = NA;
    if (!p || !m || IS_NA(price) || price <= 0) return;

    out->price = price;

    /* Acciones diluidas: contar las básicas infravalora la capitalización de
     * cualquier empresa que pague en acciones. */
    double sh = !IS_NA(p->shares_diluted) ? p->shares_diluted : p->shares_outstanding;
    if (IS_NA(sh) || sh <= 0) return;
    out->shares = sh;
    out->market_cap = price * sh;

    double debt = sum_opt(p->debt_current, p->debt_noncurrent);
    double liquid = sum_opt(p->cash, p->short_term_inv);
    out->enterprise_value = out->market_cap
                          + (IS_NA(debt) ? 0 : debt)
                          + (IS_NA(p->minority_interest) ? 0 : p->minority_interest)
                          - (IS_NA(liquid) ? 0 : liquid);

    double ev = out->enterprise_value;
    if (ev <= 0) ev = NA;    /* caja neta mayor que la capitalización */

    out->pe         = mult_pos(out->market_cap, p->net_income);
    out->pe_diluted = mult_pos(price, p->eps_diluted);
    out->ev_ebit    = mult_pos(ev, p->ebit);
    out->ev_ebitda  = mult_pos(ev, m->ebitda);
    out->ev_sales   = mult_pos(ev, p->revenue);
    out->ev_fcf     = mult_pos(ev, m->fcf);
    out->pb         = mult_pos(out->market_cap, p->equity);
    out->ps         = mult_pos(out->market_cap, p->revenue);

    /* Los yields sí admiten valores negativos: un FCF yield del -3% es
     * información real y comparable, no un artefacto. */
    out->fcf_yield      = sdiv(m->fcf, out->market_cap);
    out->earnings_yield = sdiv(p->ebit, ev);

    /* Los pagos vienen con signo positivo en el flujo de financiación
     * (son salidas de caja), de ahí el fabs. */
    if (!IS_NA(p->dividends_paid))
        out->dividend_yield = sdiv(fabs(p->dividends_paid), out->market_cap);
    if (!IS_NA(m->shareholder_payout))
        out->shareholder_yield = sdiv(fabs(m->shareholder_payout), out->market_cap);
}

/* ------------------------------------------------------------------ DCF --- */

double val_dcf(double fcf_base, double growth, double wacc,
               double terminal_growth, int years, double net_debt)
{
    if (IS_NA(fcf_base) || years <= 0) return NA;
    if (wacc <= terminal_growth) return NA;    /* la perpetuidad explota */

    double pv = 0.0, fcf = fcf_base, disc = 1.0;
    for (int t = 1; t <= years; t++) {
        fcf *= (1.0 + growth);
        disc *= (1.0 + wacc);
        pv += fcf / disc;
    }
    /* Valor terminal por perpetuidad creciente (Gordon). */
    double terminal = fcf * (1.0 + terminal_growth) / (wacc - terminal_growth);
    pv += terminal / disc;

    return pv - (IS_NA(net_debt) ? 0.0 : net_debt);
}

void val_reverse_dcf(double market_cap, double fcf_base,
                     double wacc, double terminal_growth, int years,
                     ReverseDcf *out)
{
    memset(out, 0, sizeof *out);
    out->implied_growth = NA;
    out->wacc = wacc;
    out->terminal_growth = terminal_growth;
    out->years = years;

    if (IS_NA(market_cap) || IS_NA(fcf_base) || market_cap <= 0) return;
    /* Con FCF negativo no hay tasa de crecimiento que explique nada: crecer
     * multiplicaría las pérdidas. */
    if (fcf_base <= 0) return;
    if (wacc <= terminal_growth) return;

    double lo = -0.30, hi = 0.60;
    double v_lo = val_dcf(fcf_base, lo, wacc, terminal_growth, years, 0.0);
    double v_hi = val_dcf(fcf_base, hi, wacc, terminal_growth, years, 0.0);
    if (IS_NA(v_lo) || IS_NA(v_hi)) return;

    /* Si el precio cae fuera del rango, decirlo en vez de dar el extremo. */
    if (market_cap < v_lo || market_cap > v_hi) return;

    for (int i = 0; i < 100; i++) {          /* bisección: 100 iter = precisión sobrada */
        double mid = 0.5 * (lo + hi);
        double v = val_dcf(fcf_base, mid, wacc, terminal_growth, years, 0.0);
        if (IS_NA(v)) return;
        if (v < market_cap) lo = mid; else hi = mid;
        if (hi - lo < 1e-9) break;
    }
    out->implied_growth = 0.5 * (lo + hi);
    out->converged = true;
}
