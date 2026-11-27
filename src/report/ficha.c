#include "ficha.h"
#include "../analytics/stats.h"
#include "../core/log.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

Err ficha_build(Arena *a, Db *db, const char *ticker, Date as_of, Ficha *out)
{
    memset(out, 0, sizeof *out);
    out->as_of = as_of;

    int64_t id = 0;
    TRY(db_instrument_id(db, ticker, &id));
    TRY(db_instrument_get(db, id, &out->inst));

    TRY(fin_load(a, db, id, as_of, &out->fin));
    out->has_ann = out->fin.n_ann > 0;
    out->has_ttm = out->fin.has_ttm;

    /* Último precio conocido a `as_of`: el mismo criterio point-in-time que
     * para los fundamentales, o la valoración mezclaría épocas. */
    Bar *bars = NULL;
    size_t nb = 0;
    if (db_price_load(db, a, id, 0, as_of ? as_of : 0, &bars, &nb) == OK && nb > 0) {
        out->price = bars[nb - 1].close;
        out->price_date = bars[nb - 1].d;
        out->has_price = true;
    }

    const FinPeriod *cur = out->has_ann ? &out->fin.ann[out->fin.n_ann - 1] : NULL;
    const FinPeriod *prv = out->fin.n_ann >= 2 ? &out->fin.ann[out->fin.n_ann - 2] : NULL;

    if (cur) {
        fin_metrics(cur, prv, &out->m_ann);
        if (prv) {
            const FinPeriod *p3 = out->fin.n_ann >= 3 ? &out->fin.ann[out->fin.n_ann - 3] : NULL;
            fin_metrics(prv, p3, &out->m_prev);
        }
        score_piotroski(cur, prv, &out->piotroski);
        score_beneish(cur, prv, &out->beneish);
    }

    bool used_ttm = false;
    const FinPeriod *base = fin_base(&out->fin, &used_ttm);
    out->has_ttm = used_ttm;
    if (base) {
        fin_metrics(base, prv, &out->m_ttm);
        fin_growth(&out->fin, &out->growth);

        if (out->has_price) {
            val_compute(base, &out->m_ttm, out->price, &out->val);
            score_altman(base, out->val.market_cap, &out->altman);
            score_magic_formula(base, &out->m_ttm, out->val.enterprise_value, &out->magic);
            /* WACC 9% y crecimiento terminal 2,5%: supuestos explícitos y
             * discutibles, que es justo el punto del reverse DCF. */
            val_reverse_dcf(out->val.market_cap, out->m_ttm.fcf, 0.09, 0.025, 10, &out->rdcf);
        }
    }
    return OK;
}

/* ------------------------------------------------------------- impresión --- */

static const char *fmt_money(double v, char *buf, size_t n)
{
    if (IS_NA(v)) { snprintf(buf, n, "%12s", "n/d"); return buf; }
    double a = fabs(v);
    /* Escala larga (española): 10^9 = mil millones, 10^12 = un billón.
     * Escribirlo así evita la confusión con el "billion" inglés. */
    if (a >= 1e12)      snprintf(buf, n, "%8.2f bill.", v / 1e12);
    else if (a >= 1e9)  snprintf(buf, n, "%8.2f mil M", v / 1e9);
    else if (a >= 1e6)  snprintf(buf, n, "%8.2f M    ", v / 1e6);
    else if (a >= 1e3)  snprintf(buf, n, "%8.2f k    ", v / 1e3);
    else                snprintf(buf, n, "%8.2f      ", v);
    return buf;
}

static const char *fmt_pct(double v, char *buf, size_t n)
{
    if (IS_NA(v)) snprintf(buf, n, "%8s", "n/d");
    else          snprintf(buf, n, "%7.2f%%", v * 100.0);
    return buf;
}

static const char *fmt_x(double v, char *buf, size_t n)
{
    if (IS_NA(v)) snprintf(buf, n, "%7s", "n/d");
    else          snprintf(buf, n, "%6.2fx", v);
    return buf;
}

static void hr(const char *title)
{
    printf("\n== %s ", title);
    size_t len = strlen(title);
    for (size_t i = len + 4; i < 78; i++) putchar('=');
    putchar('\n');
}

static void row_pct(const char *label, double v, const char *note)
{
    char b[32];
    printf("  %-26s %s   %s\n", label, fmt_pct(v, b, sizeof b), note ? note : "");
}

static void row_x(const char *label, double v, const char *note)
{
    char b[32];
    printf("  %-26s %8s   %s\n", label, fmt_x(v, b, sizeof b), note ? note : "");
}

static void row_money(const char *label, double v, const char *note)
{
    char b[32];
    printf("  %-26s %s   %s\n", label, fmt_money(v, b, sizeof b), note ? note : "");
}

void ficha_print(const Ficha *f)
{
    char d1[12], d2[12];

    printf("\n%s — %s\n", f->inst.ticker, f->inst.name[0] ? f->inst.name : "(sin nombre)");
    printf("%s  %s  as-of: %s\n",
           f->inst.currency, f->inst.country,
           f->as_of ? date_format(f->as_of, d1, sizeof d1) : "hoy");

    if (f->has_price)
        printf("Precio: %.2f  (cierre de %s)\n", f->price,
               date_format(f->price_date, d2, sizeof d2));
    else
        puts("Precio: n/d — ejecuta 'invest fetch' para este ticker");

    if (!f->has_ann) {
        puts("\nSin datos fundamentales. Ejecuta 'invest edgar-sync' y 'invest facts'.");
        return;
    }

    const FinPeriod *cur = &f->fin.ann[f->fin.n_ann - 1];
    bool used_ttm = false;
    const FinPeriod *base = fin_base(&f->fin, &used_ttm);
    (void)used_ttm;

    printf("Ultimo ejercicio: %s (publicado %s)   ejercicios en base: %zu\n",
           date_format(cur->period_end, d1, sizeof d1),
           date_format(cur->filed, d2, sizeof d2), f->fin.n_ann);
    printf("Base de calculo: %s%s\n",
           f->has_ttm ? "TTM (ultimos 12 meses)" : "ultimo ejercicio cerrado",
           f->fin.q4_derived ? "  [Q4 derivado del 10-K]" : "");

    /* ------------------------------------------------------------------- */
    hr("CUENTA DE RESULTADOS");
    row_money("Ingresos",            base->revenue, NULL);
    row_money("Beneficio bruto",     !IS_NA(base->gross_profit) ? base->gross_profit
                                   : (base->revenue - base->cogs), NULL);
    row_money("EBIT",                base->ebit, NULL);
    row_money("EBITDA",              f->m_ttm.ebitda, NULL);
    row_money("Beneficio neto",      base->net_income, NULL);
    row_money("Flujo de caja libre", f->m_ttm.fcf, "CFO - CapEx");
    row_money("FCF sin SBC",         f->m_ttm.fcf_ex_sbc, "restando pago en acciones");

    hr("MARGENES");
    row_pct("Margen bruto",      f->m_ttm.gross_margin, NULL);
    row_pct("Margen operativo",  f->m_ttm.oper_margin, NULL);
    row_pct("Margen neto",       f->m_ttm.net_margin, NULL);
    row_pct("Margen FCF",        f->m_ttm.fcf_margin, NULL);

    hr("CALIDAD DEL NEGOCIO");
    row_pct("ROIC",              f->m_ttm.roic, "NOPAT / capital invertido");
    row_pct("ROIC ex-goodwill",  f->m_ttm.roic_ex_goodwill, "sin el precio de las compras");
    row_pct("ROE",               f->m_ttm.roe, NULL);
    row_pct("ROA",               f->m_ttm.roa, NULL);
    row_pct("Gross profitability", f->m_ttm.gross_profitability, "Novy-Marx (2013)");
    row_x  ("Conversion a caja", f->m_ttm.cash_conversion, "CFO / EBITDA; sano > 0,8");
    row_pct("Accruals",          f->m_ttm.accruals, "Sloan (1996); cuanto mas bajo, mejor");
    row_pct("Tipo impositivo",   f->m_ttm.tax_rate, NULL);

    hr("SOLVENCIA");
    row_money("Deuda total",     f->m_ttm.total_debt, NULL);
    row_money("Deuda neta",      f->m_ttm.net_debt, "negativa = caja neta");
    row_x  ("Deuda neta / EBITDA", f->m_ttm.net_debt_ebitda, "> 3 es apalancamiento alto");
    row_x  ("Cobertura intereses", f->m_ttm.interest_coverage, "< 3 es fragil");
    row_x  ("Current ratio",     f->m_ttm.current_ratio, NULL);
    row_pct("Fondos propios / activo", f->m_ttm.equity_ratio, NULL);

    hr("CRECIMIENTO");
    row_pct("Ventas CAGR 3a",   f->growth.revenue_cagr_3, NULL);
    row_pct("Ventas CAGR 5a",   f->growth.revenue_cagr_5, NULL);
    row_pct("Ventas CAGR 10a",  f->growth.revenue_cagr_10, NULL);
    row_pct("EBIT CAGR 5a",     f->growth.ebit_cagr_5, NULL);
    row_pct("FCF CAGR 5a",      f->growth.fcf_cagr_5, NULL);
    row_pct("BPA CAGR 5a",      f->growth.eps_cagr_5, NULL);
    row_x  ("Consistencia (R2)", f->growth.revenue_trend_r2,
            "1 = crece como un reloj");
    row_pct("Dilucion 1a",      f->m_ttm.dilution_1y, "positivo = te diluyen");

    /* ------------------------------------------------------------------- */
    if (f->has_price) {
        hr("VALORACION");
        row_money("Capitalizacion",  f->val.market_cap, NULL);
        row_money("Enterprise value", f->val.enterprise_value, "cap + deuda - caja");
        row_x  ("PER",               f->val.pe, NULL);
        row_x  ("EV / EBIT",         f->val.ev_ebit, "el mejor multiplo general");
        row_x  ("EV / EBITDA",       f->val.ev_ebitda, NULL);
        row_x  ("EV / Ventas",       f->val.ev_sales, NULL);
        row_x  ("EV / FCF",          f->val.ev_fcf, NULL);
        row_x  ("P / VC",            f->val.pb, "roto para tecnologia");
        row_pct("FCF yield",         f->val.fcf_yield, NULL);
        row_pct("Earnings yield",    f->val.earnings_yield, "EBIT/EV (Greenblatt)");
        row_pct("Dividend yield",    f->val.dividend_yield, NULL);
        row_pct("Shareholder yield", f->val.shareholder_yield, "dividendos + recompras");

        hr("QUE DESCUENTA EL PRECIO (reverse DCF)");
        if (f->rdcf.converged) {
            printf("  Con WACC %.1f%% y crecimiento terminal %.1f%% a %d anios,\n",
                   f->rdcf.wacc * 100, f->rdcf.terminal_growth * 100, f->rdcf.years);
            printf("  el precio actual descuenta un crecimiento del FCF del %.2f%% anual.\n",
                   f->rdcf.implied_growth * 100);
            printf("\n  Compara con el FCF CAGR 5a real: %s\n",
                   IS_NA(f->growth.fcf_cagr_5) ? "n/d" : "");
            if (!IS_NA(f->growth.fcf_cagr_5))
                printf("    real %.2f%%  vs  implicito %.2f%%  ->  %s\n",
                       f->growth.fcf_cagr_5 * 100, f->rdcf.implied_growth * 100,
                       f->growth.fcf_cagr_5 > f->rdcf.implied_growth
                         ? "el mercado pide MENOS de lo que ha venido dando"
                         : "el mercado pide MAS de lo que ha venido dando");
            puts("\n  Ojo: esto no es un precio objetivo. Es la pregunta que hay que\n"
                 "  responder: el crecimiento implicito, .te lo crees?");
        } else {
            puts("  No calculable (FCF no positivo, o el precio cae fuera del rango"
                 " de busqueda).");
        }
    }

    /* ------------------------------------------------------------------- */
    hr("SENALES DE ALERTA");
    if (f->piotroski.score >= 0) {
        const Piotroski *pz = &f->piotroski;
        printf("  Piotroski F-Score        %d/9   (%d criterios evaluables)\n",
               pz->score, pz->available);
        printf("      %c ROA>0   %c CFO>0   %c ROA sube   %c CFO>BN\n",
               pz->roa_pos?'+':'-', pz->cfo_pos?'+':'-',
               pz->roa_up?'+':'-', pz->quality_accruals?'+':'-');
        printf("      %c menos deuda LP   %c liquidez sube   %c sin dilucion\n",
               pz->leverage_down?'+':'-', pz->current_up?'+':'-', pz->no_dilution?'+':'-');
        printf("      %c margen sube   %c rotacion sube\n",
               pz->margin_up?'+':'-', pz->turnover_up?'+':'-');
        if (pz->score >= 7)      puts("      -> solido");
        else if (pz->score <= 3) puts("      -> debil: cuidado con la trampa de valor");
    } else {
        puts("  Piotroski F-Score        n/d (faltan datos del ejercicio anterior)");
    }

    if (!IS_NA(f->altman.z))
        printf("  Altman Z-Score           %.2f  (zona %s)%s\n", f->altman.z, f->altman.zone,
               f->altman.z < 1.81 ? "  <-- REVISAR" : "");
    else
        puts("  Altman Z-Score           n/d");
    puts("      No aplicable a bancos, aseguradoras ni REITs.");

    if (!IS_NA(f->beneish.m))
        printf("  Beneish M-Score          %.2f  (%s)%s\n", f->beneish.m,
               f->beneish.flag ? "por encima de -1,78" : "normal",
               f->beneish.flag ? "  <-- revisar a mano, NO excluir en automatico" : "");
    else
        printf("  Beneish M-Score          n/d (%d/8 variables)\n", f->beneish.available);

    if (!IS_NA(f->m_ttm.dilution_1y) && f->m_ttm.dilution_1y > 0.03)
        printf("  !! Dilucion del %.1f%% en un anio\n", f->m_ttm.dilution_1y * 100);
    if (!IS_NA(f->m_ttm.accruals) && f->m_ttm.accruals > 0.10)
        puts("  !! Accruals altos: el beneficio no viene respaldado por caja");
    if (!IS_NA(f->m_ttm.interest_coverage) && f->m_ttm.interest_coverage < 3.0)
        puts("  !! Cobertura de intereses por debajo de 3");

    hr("SERIE ANUAL");
    printf("  %-11s %13s %13s %13s %9s %9s\n",
           "CIERRE", "INGRESOS", "EBIT", "FCF", "M.OPER", "ROIC");
    size_t from = f->fin.n_ann > 10 ? f->fin.n_ann - 10 : 0;
    for (size_t i = from; i < f->fin.n_ann; i++) {
        const FinPeriod *p = &f->fin.ann[i];
        FinMetrics m;
        fin_metrics(p, i > 0 ? &f->fin.ann[i - 1] : NULL, &m);
        char b1[32], b2[32], b3[32], b4[32], b5[32];
        printf("  %-11s %s %s %s %s %s\n",
               date_format(p->period_end, d1, sizeof d1),
               fmt_money(p->revenue, b1, sizeof b1),
               fmt_money(p->ebit, b2, sizeof b2),
               fmt_money(m.fcf, b3, sizeof b3),
               fmt_pct(m.oper_margin, b4, sizeof b4),
               fmt_pct(m.roic, b5, sizeof b5));
    }

    puts("\nEsto NO es asesoramiento financiero ni una recomendacion de compra o venta.");
    puts("Es el resultado de un modelo con supuestos explicitos que debes revisar.");
}
