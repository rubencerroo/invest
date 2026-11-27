#include "scores.h"
#include "stats.h"

#include <math.h>
#include <string.h>

static double sdiv(double num, double den)
{
    if (IS_NA(num) || IS_NA(den) || den == 0.0) return NA;
    return num / den;
}

static double sum_opt(double a, double b)
{
    if (IS_NA(a) && IS_NA(b)) return NA;
    return (IS_NA(a) ? 0 : a) + (IS_NA(b) ? 0 : b);
}

/* Evalúa un criterio binario que puede no ser evaluable.
 * Devuelve 1 (cumple), 0 (no cumple) o -1 (sin datos). */
static int crit(double value, double threshold, bool greater)
{
    if (IS_NA(value)) return -1;
    return (greater ? value > threshold : value < threshold) ? 1 : 0;
}

/* ------------------------------------------------------------- Piotroski --- */

void score_piotroski(const FinPeriod *cur, const FinPeriod *prev, Piotroski *out)
{
    memset(out, 0, sizeof *out);
    out->score = -1;
    if (!cur || !prev) return;

    double roa_c = sdiv(cur->net_income, cur->assets);
    double roa_p = sdiv(prev->net_income, prev->assets);

    double lev_c = sdiv(cur->debt_noncurrent, cur->assets);
    double lev_p = sdiv(prev->debt_noncurrent, prev->assets);

    double cr_c = sdiv(cur->current_assets, cur->current_liabilities);
    double cr_p = sdiv(prev->current_assets, prev->current_liabilities);

    double gp_c = !IS_NA(cur->gross_profit) ? cur->gross_profit
                : (!IS_NA(cur->revenue) && !IS_NA(cur->cogs) ? cur->revenue - cur->cogs : NA);
    double gp_p = !IS_NA(prev->gross_profit) ? prev->gross_profit
                : (!IS_NA(prev->revenue) && !IS_NA(prev->cogs) ? prev->revenue - prev->cogs : NA);
    double gm_c = sdiv(gp_c, cur->revenue);
    double gm_p = sdiv(gp_p, prev->revenue);

    double at_c = sdiv(cur->revenue, cur->assets);
    double at_p = sdiv(prev->revenue, prev->assets);

    int c[9];
    /* Rentabilidad */
    c[0] = crit(roa_c, 0.0, true);
    c[1] = crit(cur->cfo, 0.0, true);
    c[2] = (IS_NA(roa_c) || IS_NA(roa_p)) ? -1 : (roa_c > roa_p);
    /* CFO > beneficio neto: el beneficio viene respaldado por caja. */
    c[3] = (IS_NA(cur->cfo) || IS_NA(cur->net_income)) ? -1 : (cur->cfo > cur->net_income);
    /* Solvencia */
    c[4] = (IS_NA(lev_c) || IS_NA(lev_p)) ? -1 : (lev_c < lev_p);
    c[5] = (IS_NA(cr_c) || IS_NA(cr_p)) ? -1 : (cr_c > cr_p);
    c[6] = (IS_NA(cur->shares_diluted) || IS_NA(prev->shares_diluted))
         ? -1 : (cur->shares_diluted <= prev->shares_diluted * 1.0001);
    /* Eficiencia */
    c[7] = (IS_NA(gm_c) || IS_NA(gm_p)) ? -1 : (gm_c > gm_p);
    c[8] = (IS_NA(at_c) || IS_NA(at_p)) ? -1 : (at_c > at_p);

    int score = 0, avail = 0;
    for (int i = 0; i < 9; i++) {
        if (c[i] < 0) continue;
        avail++;
        score += c[i];
    }

    out->roa_pos          = c[0] == 1;
    out->cfo_pos          = c[1] == 1;
    out->roa_up           = c[2] == 1;
    out->quality_accruals = c[3] == 1;
    out->leverage_down    = c[4] == 1;
    out->current_up       = c[5] == 1;
    out->no_dilution      = c[6] == 1;
    out->margin_up        = c[7] == 1;
    out->turnover_up      = c[8] == 1;
    out->available = avail;
    /* Con menos de 6 criterios evaluables el score no es comparable con el de
     * otra empresa: mejor decir "no lo sé" que dar un 4 que significa otra cosa. */
    out->score = (avail >= 6) ? score : -1;
}

/* ---------------------------------------------------------------- Altman --- */

void score_altman(const FinPeriod *p, double market_cap, Altman *out)
{
    memset(out, 0, sizeof *out);
    out->z = out->x1 = out->x2 = out->x3 = out->x4 = out->x5 = NA;
    out->zone = "n/d";
    if (!p) return;

    double wc = (!IS_NA(p->current_assets) && !IS_NA(p->current_liabilities))
              ? p->current_assets - p->current_liabilities : NA;

    out->x1 = sdiv(wc, p->assets);
    out->x2 = sdiv(p->retained_earnings, p->assets);
    out->x3 = sdiv(p->ebit, p->assets);
    out->x4 = sdiv(market_cap, p->liabilities);
    out->x5 = sdiv(p->revenue, p->assets);

    if (IS_NA(out->x1) || IS_NA(out->x2) || IS_NA(out->x3) ||
        IS_NA(out->x4) || IS_NA(out->x5)) return;

    out->z = 1.2 * out->x1 + 1.4 * out->x2 + 3.3 * out->x3
           + 0.6 * out->x4 + 1.0 * out->x5;

    out->zone = (out->z > 2.99) ? "segura" : (out->z >= 1.81 ? "gris" : "riesgo");
}

/* --------------------------------------------------------------- Beneish --- */

void score_beneish(const FinPeriod *cur, const FinPeriod *prev, Beneish *out)
{
    memset(out, 0, sizeof *out);
    out->m = out->dsri = out->gmi = out->aqi = out->sgi = NA;
    out->depi = out->sgai = out->lvgi = out->tata = NA;
    if (!cur || !prev) return;

    /* DSRI: días de cobro. Si las ventas crecen menos que los clientes,
     * puede haber ventas reconocidas que nadie va a pagar. */
    double dsr_c = sdiv(cur->receivables, cur->revenue);
    double dsr_p = sdiv(prev->receivables, prev->revenue);
    out->dsri = sdiv(dsr_c, dsr_p);

    /* GMI: deterioro del margen bruto (>1 = empeora). */
    double gp_c = !IS_NA(cur->gross_profit) ? cur->gross_profit
                : (!IS_NA(cur->revenue) && !IS_NA(cur->cogs) ? cur->revenue - cur->cogs : NA);
    double gp_p = !IS_NA(prev->gross_profit) ? prev->gross_profit
                : (!IS_NA(prev->revenue) && !IS_NA(prev->cogs) ? prev->revenue - prev->cogs : NA);
    out->gmi = sdiv(sdiv(gp_p, prev->revenue), sdiv(gp_c, cur->revenue));

    /* AQI: calidad del activo — peso de lo que no es circulante ni inmovilizado
     * material, es decir, de lo capitalizable a discreción. */
    double aq_c = NA, aq_p = NA;
    if (!IS_NA(cur->assets) && cur->assets > 0) {
        double hard = sum_opt(cur->current_assets, cur->ppe_net);
        if (!IS_NA(hard)) aq_c = 1.0 - hard / cur->assets;
    }
    if (!IS_NA(prev->assets) && prev->assets > 0) {
        double hard = sum_opt(prev->current_assets, prev->ppe_net);
        if (!IS_NA(hard)) aq_p = 1.0 - hard / prev->assets;
    }
    out->aqi = sdiv(aq_c, aq_p);

    /* SGI: crecimiento de ventas. Crecer no es malo; crecer mucho crea presión
     * por seguir creciendo, y ahí aparecen las tentaciones. */
    out->sgi = sdiv(cur->revenue, prev->revenue);

    /* DEPI: ¿se ha ralentizado la amortización para inflar el beneficio? */
    double dep_rate_c = sdiv(cur->dep_amort, sum_opt(cur->ppe_net, cur->dep_amort));
    double dep_rate_p = sdiv(prev->dep_amort, sum_opt(prev->ppe_net, prev->dep_amort));
    out->depi = sdiv(dep_rate_p, dep_rate_c);

    /* SGAI: gastos de estructura sobre ventas. */
    out->sgai = sdiv(sdiv(cur->sga, cur->revenue), sdiv(prev->sga, prev->revenue));

    /* LVGI: apalancamiento. */
    double lv_c = sdiv(cur->liabilities, cur->assets);
    double lv_p = sdiv(prev->liabilities, prev->assets);
    out->lvgi = sdiv(lv_c, lv_p);

    /* TATA: devengos totales sobre activo. La variable con más peso, y con
     * razón: mide cuánto del beneficio no es caja. */
    out->tata = sdiv((IS_NA(cur->net_income) || IS_NA(cur->cfo)) ? NA
                                                                : cur->net_income - cur->cfo,
                     cur->assets);

    const double v[8]  = { out->dsri, out->gmi, out->aqi, out->sgi,
                           out->depi, out->sgai, out->lvgi, out->tata };
    const double w[8]  = { 0.920, 0.528, 0.404, 0.892, 0.115, -0.172, -0.327, 4.679 };
    /* Orden de los pesos: DSRI, GMI, AQI, SGI, DEPI, SGAI, LVGI, TATA. */

    int avail = 0;
    double m = -4.84;
    for (int i = 0; i < 8; i++) {
        if (IS_NA(v[i]) || !isfinite(v[i])) continue;
        m += w[i] * v[i];
        avail++;
    }
    out->available = avail;
    /* Con la mitad de las variables el umbral de -1.78 no significa nada. */
    if (avail >= 6) {
        out->m = m;
        out->flag = m > -1.78;
    }
}

/* ---------------------------------------------------------- Magic Formula --- */

void score_magic_formula(const FinPeriod *p, const FinMetrics *m,
                         double enterprise_value, MagicFormula *out)
{
    memset(out, 0, sizeof *out);
    out->earnings_yield = NA;
    out->roic = NA;
    if (!p || !m) return;
    /* Con EV negativo (más caja que capitalización + deuda) el earnings yield
     * sale positivo por el motivo equivocado. */
    if (!IS_NA(enterprise_value) && enterprise_value > 0)
        out->earnings_yield = sdiv(p->ebit, enterprise_value);
    out->roic = m->roic;
}
