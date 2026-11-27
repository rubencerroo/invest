#include "reports.h"
#include "../analytics/cov.h"
#include "../analytics/stats.h"
#include "../core/log.h"
#include "html.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *money(double v, char *b, size_t n)
{
    if (IS_NA(v)) { snprintf(b, n, "n/d"); return b; }
    double a = fabs(v);
    if (a >= 1e12)      snprintf(b, n, "%.2f bill.", v / 1e12);
    else if (a >= 1e9)  snprintf(b, n, "%.2f mil M", v / 1e9);
    else if (a >= 1e6)  snprintf(b, n, "%.2f M", v / 1e6);
    else if (a >= 1e3)  snprintf(b, n, "%.2f k", v / 1e3);
    else                snprintf(b, n, "%.2f", v);
    return b;
}

static const char *pct_s(double v, char *b, size_t n)
{
    if (IS_NA(v)) snprintf(b, n, "n/d");
    else          snprintf(b, n, "%.2f%%", v * 100.0);
    return b;
}

void report_disclaimer(Html *h)
{
    html_note(h, "Esto NO es asesoramiento financiero. Los numeros salen de un modelo "
                 "con supuestos explicitos; reviselos antes de tomar ninguna decision. "
                 "Resultados pasados, simulados o reales, no predicen los futuros.");
}

/* ----------------------------------------------------------------- ficha --- */

Err report_ficha_html(Arena *a, const Ficha *f, const char *path)
{
    (void)a;
    Html h;
    char title[160], b1[48], b2[48], d1[12], d2[12];
    snprintf(title, sizeof title, "%s — ficha", f->inst.ticker);
    TRY(html_open(&h, path, title));

    html_h1(&h, "%s — %s", f->inst.ticker,
            f->inst.name[0] ? f->inst.name : "(sin nombre)");
    html_raw(&h, "<p class=\"sub\">%s · %s · %s · as-of %s</p>\n",
             f->inst.sector[0] ? f->inst.sector : "sin sector",
             f->inst.currency, f->inst.country,
             f->as_of ? date_format(f->as_of, d1, sizeof d1) : "hoy");

    if (!f->has_ann) {
        html_warn(&h, "Sin datos fundamentales. Ejecute 'facts' para este ticker.");
        html_close(&h);
        return OK;
    }

    const FinPeriod *cur = &f->fin.ann[f->fin.n_ann - 1];
    bool used_ttm = false;
    fin_base(&f->fin, &used_ttm);

    html_kpi_begin(&h);
    if (f->has_price) {
        snprintf(b1, sizeof b1, "%.2f", f->price);
        html_kpi(&h, "Precio", b1, date_format(f->price_date, d1, sizeof d1));
        html_kpi(&h, "Capitalizacion", money(f->val.market_cap, b2, sizeof b2), NULL);
        snprintf(b1, sizeof b1, "%.1fx", f->val.ev_ebit);
        html_kpi(&h, "EV / EBIT", IS_NA(f->val.ev_ebit) ? "n/d" : b1,
                 "el mejor multiplo general");
    }
    html_kpi(&h, "ROIC", pct_s(f->m_ttm.roic, b1, sizeof b1), "NOPAT / capital invertido");
    html_kpi(&h, "Margen operativo", pct_s(f->m_ttm.oper_margin, b2, sizeof b2), NULL);
    html_kpi(&h, "FCF", money(f->m_ttm.fcf, b1, sizeof b1), "CFO menos CapEx");
    html_kpi_end(&h);

    html_p(&h, "Ultimo ejercicio %s (publicado %s). Base de calculo: %s.",
           date_format(cur->period_end, d1, sizeof d1),
           date_format(cur->filed, d2, sizeof d2),
           used_ttm ? "TTM, ultimos doce meses" : "ultimo ejercicio cerrado");

    /* Serie anual con gráfico. */
    size_t n = f->fin.n_ann;
    size_t from = n > 12 ? n - 12 : 0;
    size_t k = n - from;

    static const char *hdr[] = { "Cierre", "Ingresos", "EBIT", "FCF",
                                 "M. operativo", "ROIC", "Deuda neta" };
    html_h2(&h, "Serie anual");
    html_table_begin(&h, hdr, 7, "lrrrrrr");
    for (size_t i = from; i < n; i++) {
        const FinPeriod *p = &f->fin.ann[i];
        FinMetrics m;
        fin_metrics(p, i > 0 ? &f->fin.ann[i - 1] : NULL, &m);
        html_row_begin(&h);
        html_cell(&h, "%s", date_format(p->period_end, d1, sizeof d1));
        html_cell(&h, "%s", money(p->revenue, b1, sizeof b1));
        html_cell(&h, "%s", money(p->ebit, b2, sizeof b2));
        html_cell(&h, "%s", money(m.fcf, b1, sizeof b1));
        html_cell_pct(&h, m.oper_margin);
        html_cell_pct(&h, m.roic);
        html_cell(&h, "%s", money(m.net_debt, b2, sizeof b2));
        html_row_end(&h);
    }
    html_table_end(&h);

    /* Gráfico de ingresos y EBIT por año. */
    if (k >= 2) {
        int *years = (int *)malloc(k * sizeof(int));
        double *rev = (double *)malloc(k * sizeof(double));
        double *ebit = (double *)malloc(k * sizeof(double));
        if (years && rev && ebit) {
            for (size_t i = 0; i < k; i++) {
                years[i] = date_year(f->fin.ann[from + i].period_end);
                rev[i] = f->fin.ann[from + i].revenue / 1e9;
                ebit[i] = f->fin.ann[from + i].ebit / 1e9;
            }
            html_year_bars(&h, "Ingresos y EBIT por ejercicio (mil M)",
                           years, rev, ebit, k, "Ingresos", "EBIT");
        }
        free(years); free(rev); free(ebit);
    }

    /* Márgenes y calidad. */
    html_h2(&h, "Calidad del negocio");
    static const char *hq[] = { "Metrica", "Valor", "Nota" };
    html_table_begin(&h, hq, 3, "lrl");
    struct { const char *l; double v; bool pct; const char *note; } rows[] = {
        { "Margen bruto", f->m_ttm.gross_margin, true, "" },
        { "Margen operativo", f->m_ttm.oper_margin, true, "" },
        { "Margen neto", f->m_ttm.net_margin, true, "" },
        { "Margen FCF", f->m_ttm.fcf_margin, true, "" },
        { "ROIC", f->m_ttm.roic, true, "la metrica de calidad real" },
        { "ROIC ex-goodwill", f->m_ttm.roic_ex_goodwill, true, "sin el precio de las compras" },
        { "ROE", f->m_ttm.roe, true, "se infla con deuda y recompras" },
        { "Gross profitability", f->m_ttm.gross_profitability, true, "Novy-Marx (2013)" },
        { "Conversion a caja", f->m_ttm.cash_conversion, false, "CFO/EBITDA; sano > 0,8" },
        { "Accruals", f->m_ttm.accruals, true, "Sloan (1996); cuanto mas bajo, mejor" },
        { "Deuda neta / EBITDA", f->m_ttm.net_debt_ebitda, false, "> 3 es apalancamiento alto" },
        { "Cobertura intereses", f->m_ttm.interest_coverage, false, "< 3 es fragil" },
        { "Dilucion 1 anio", f->m_ttm.dilution_1y, true, "positivo = le diluyen" },
    };
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        html_row_begin(&h);
        html_cell(&h, "%s", rows[i].l);
        if (rows[i].pct) html_cell_pct(&h, rows[i].v);
        else             html_cell_num(&h, rows[i].v, 2, "x");
        html_cell(&h, "%s", rows[i].note);
        html_row_end(&h);
    }
    html_table_end(&h);

    /* Valoración y reverse DCF. */
    if (f->has_price) {
        html_h2(&h, "Valoracion");
        static const char *hv[] = { "Multiplo", "Valor" };
        html_table_begin(&h, hv, 2, "lr");
        struct { const char *l; double v; bool pct; } vs[] = {
            { "PER", f->val.pe, false }, { "EV / EBIT", f->val.ev_ebit, false },
            { "EV / EBITDA", f->val.ev_ebitda, false }, { "EV / Ventas", f->val.ev_sales, false },
            { "EV / FCF", f->val.ev_fcf, false }, { "P / VC", f->val.pb, false },
            { "FCF yield", f->val.fcf_yield, true },
            { "Earnings yield", f->val.earnings_yield, true },
            { "Dividend yield", f->val.dividend_yield, true },
            { "Shareholder yield", f->val.shareholder_yield, true },
        };
        for (size_t i = 0; i < sizeof vs / sizeof *vs; i++) {
            html_row_begin(&h);
            html_cell(&h, "%s", vs[i].l);
            if (vs[i].pct) html_cell_pct(&h, vs[i].v);
            else           html_cell_num(&h, vs[i].v, 2, "x");
            html_row_end(&h);
        }
        html_table_end(&h);

        html_h2(&h, "Que descuenta el precio");
        if (f->rdcf.converged) {
            html_p(&h, "Con un WACC del %.1f%% y un crecimiento terminal del %.1f%% a %d anios, "
                       "el precio actual descuenta un crecimiento del flujo de caja libre del "
                       "%.2f%% anual.",
                   f->rdcf.wacc * 100, f->rdcf.terminal_growth * 100, f->rdcf.years,
                   f->rdcf.implied_growth * 100);
            if (!IS_NA(f->growth.fcf_cagr_5))
                html_p(&h, "El FCF real de los ultimos 5 anios crecio al %.2f%%: el mercado pide "
                           "%s de lo que ha venido dando.",
                       f->growth.fcf_cagr_5 * 100,
                       f->growth.fcf_cagr_5 > f->rdcf.implied_growth ? "MENOS" : "MAS");
            html_note(&h, "Esto no es un precio objetivo. Es la pregunta que hay que responder: "
                          "ese crecimiento implicito, .se lo cree?");
        } else {
            html_p(&h, "No calculable: el flujo de caja libre no es positivo, o el precio cae "
                       "fuera del rango de busqueda.");
        }
    }

    /* Señales. */
    html_h2(&h, "Senales de alerta");
    static const char *hs[] = { "Indicador", "Valor", "Lectura" };
    html_table_begin(&h, hs, 3, "lrl");

    html_row_begin(&h);
    html_cell(&h, "Piotroski F-Score");
    if (f->piotroski.score >= 0) html_cell(&h, "%d/9", f->piotroski.score);
    else                          html_cell(&h, "n/d");
    html_cell_tag(&h, f->piotroski.score >= 7 ? "solido"
                    : (f->piotroski.score >= 0 && f->piotroski.score <= 3 ? "debil" : "normal"),
                  f->piotroski.score >= 7 ? "ok"
                    : (f->piotroski.score >= 0 && f->piotroski.score <= 3 ? "bad" : "warn"));
    html_row_end(&h);

    html_row_begin(&h);
    html_cell(&h, "Altman Z-Score");
    html_cell_num(&h, f->altman.z, 2, "");
    html_cell_tag(&h, f->altman.zone,
                  strcmp(f->altman.zone, "segura") == 0 ? "ok"
                    : (strcmp(f->altman.zone, "riesgo") == 0 ? "bad" : "warn"));
    html_row_end(&h);

    html_row_begin(&h);
    html_cell(&h, "Beneish M-Score");
    html_cell_num(&h, f->beneish.m, 2, "");
    html_cell_tag(&h, IS_NA(f->beneish.m) ? "n/d" : (f->beneish.flag ? "revisar" : "normal"),
                  f->beneish.flag ? "bad" : "ok");
    html_row_end(&h);
    html_table_end(&h);

    html_p(&h, "El Altman no es aplicable a bancos, aseguradoras ni REIT. El M-Score tiene "
               "muchos falsos positivos: sirve para marcar una revision manual, nunca para "
               "excluir en automatico.");

    report_disclaimer(&h);
    html_close(&h);
    return OK;
}

/* --------------------------------------------------------------- screener --- */

Err report_screen_html(Arena *a, const Universe *u, const FactorScore *fs,
                       const FactorWeights *w, int top, Date as_of, const char *path)
{
    (void)a;
    Html h;
    char d1[12], b1[48];
    TRY(html_open(&h, path, "Screener"));

    html_h1(&h, "Screener multifactor");
    html_raw(&h, "<p class=\"sub\">as-of %s · %zu evaluados · %zu pasan filtros</p>\n",
             as_of ? date_format(as_of, d1, sizeof d1) : "hoy",
             u->n_evaluated, u->n_cand);

    size_t elig = 0;
    for (size_t i = 0; i < u->n_cand; i++) if (fs[i].eligible) elig++;

    html_kpi_begin(&h);
    snprintf(b1, sizeof b1, "%zu", u->n_cand);
    html_kpi(&h, "Candidatos", b1, "pasan los filtros duros");
    snprintf(b1, sizeof b1, "%zu", elig);
    html_kpi(&h, "Elegibles", b1, "sin veto de calidad ni momentum");
    snprintf(b1, sizeof b1, "%.0f / %.0f / %.0f / %.0f / %.0f",
             w->value * 100, w->quality * 100, w->momentum * 100,
             w->lowvol * 100, w->growth * 100);
    html_kpi(&h, "Pesos V/Q/M/L/C", b1, "fijados a priori, no optimizados");
    html_kpi_end(&h);

    html_h2(&h, "Ranking");
    static const char *hdr[] = { "#", "Ticker", "Sector", "Score", "Value", "Quality",
                                 "Momentum", "Low-vol", "Growth", "EV/EBIT", "ROIC", "Avisos" };
    html_table_begin(&h, hdr, 12, "rllrrrrrrrrl");

    int shown = 0;
    for (int rank = 1; rank <= (int)u->n_cand && (top <= 0 || shown < top); rank++) {
        size_t i = u->n_cand;
        for (size_t j = 0; j < u->n_cand; j++) if (fs[j].rank == rank) { i = j; break; }
        if (i == u->n_cand || IS_NA(fs[i].composite)) continue;

        const Candidate *c = &u->cand[i];
        html_row_begin(&h);
        html_cell(&h, "%d", rank);
        html_cell(&h, "%s", c->ticker);
        html_cell(&h, "%s", sector_name(c->sector));
        html_cell(&h, "%d", (int)lround(fs[i].composite * 100));
        html_cell_num(&h, IS_NA(fs[i].value) ? NA : fs[i].value * 100, 0, "");
        html_cell_num(&h, IS_NA(fs[i].quality) ? NA : fs[i].quality * 100, 0, "");
        html_cell_num(&h, IS_NA(fs[i].momentum) ? NA : fs[i].momentum * 100, 0, "");
        html_cell_num(&h, IS_NA(fs[i].lowvol) ? NA : fs[i].lowvol * 100, 0, "");
        html_cell_num(&h, IS_NA(fs[i].growth) ? NA : fs[i].growth * 100, 0, "");
        html_cell_num(&h, c->ev_ebit, 1, "x");
        html_cell_pct(&h, c->roic);

        const char *tag = "", *kind = "ok";
        if (IS_NA(fs[i].quality))      { tag = "sin calidad"; kind = "bad"; }
        else if (fs[i].veto_quality)   { tag = "VETO calidad"; kind = "bad"; }
        else if (fs[i].veto_momentum)  { tag = "aplazar"; kind = "warn"; }
        else if (fs[i].flag_accounting){ tag = "M-Score"; kind = "warn"; }
        else if (fs[i].eligible)       { tag = "elegible"; kind = "ok"; }
        html_cell_tag(&h, tag, kind);
        html_row_end(&h);
        shown++;
    }
    html_table_end(&h);

    html_note(&h, "Los sub-scores son PERCENTILES DENTRO DEL SECTOR (0-100). Un EV/EBIT de 8 "
                  "es caro en un banco y barato en software: compararlos en bruto produciria "
                  "una cartera que solo compra el sector mas castigado del momento.");

    /* Descartes. */
    html_h2(&h, "Por que se descartaron los demas");
    static const char *hr2[] = { "Motivo", "Cuantos" };
    html_table_begin(&h, hr2, 2, "lr");
    for (int r = 1; r < REJ__COUNT; r++) {
        if (!u->by_reason[r]) continue;
        html_row_begin(&h);
        html_cell(&h, "%s", universe_reject_name((RejectReason)r));
        html_cell(&h, "%zu", u->by_reason[r]);
        html_row_end(&h);
    }
    html_table_end(&h);

    /* Reparto por sector. */
    double vals[SEC__COUNT];
    const char *labels[SEC__COUNT];
    size_t ns = 0;
    for (Sector s = 1; s < SEC__COUNT; s++) {
        size_t cnt = 0;
        for (size_t i = 0; i < u->n_cand; i++) if (u->cand[i].sector == s) cnt++;
        if (!cnt) continue;
        labels[ns] = sector_name(s);
        vals[ns] = (double)cnt;
        ns++;
    }
    if (ns) html_bar_chart(&h, "Candidatos por sector", labels, vals, ns, "");

    html_warn(&h, "Un ranking alto significa que la empresa puntua bien EN EL MODELO, no que "
                  "vaya a subir. Revise cada candidato antes de hacer nada.");
    report_disclaimer(&h);
    html_close(&h);
    return OK;
}

/* -------------------------------------------------------------- cartera --- */

Err report_portfolio_html(Arena *a, Db *db, const Portfolio *pf, const char *path)
{
    Html h;
    char d1[12], b1[48], b2[48];
    TRY(html_open(&h, path, "Cartera"));

    html_h1(&h, "Cartera");
    html_raw(&h, "<p class=\"sub\">a %s · %zu operaciones desde %s</p>\n",
             date_format(pf->as_of, d1, sizeof d1), pf->n_tx,
             pf->first_tx ? date_format(pf->first_tx, b1, sizeof b1) : "-");

    if (pf->n == 0) {
        html_warn(&h, "Sin posiciones abiertas. Registre operaciones con 'tx add'.");
        report_disclaimer(&h);
        html_close(&h);
        return OK;
    }

    html_kpi_begin(&h);
    html_kpi(&h, "Valor total", money((double)pf->total_value / 100.0, b1, sizeof b1), NULL);
    html_kpi(&h, "Posiciones", money((double)pf->market_value / 100.0, b2, sizeof b2), NULL);
    html_kpi(&h, "Efectivo", money((double)pf->cash / 100.0, b1, sizeof b1), NULL);
    snprintf(b2, sizeof b2, "%.2f", (double)pf->unrealized / 100.0);
    html_kpi(&h, "Plusvalia latente", b2,
             pf->cost_basis > 0 ? (snprintf(b1, sizeof b1, "%+.2f%% sobre coste",
                 100.0 * (double)pf->unrealized / (double)pf->cost_basis), b1) : NULL);
    if (pf->contributed > 0) {
        snprintf(b1, sizeof b1, "%+.2f%%",
                 100.0 * (double)(pf->total_value - pf->contributed) / (double)pf->contributed);
        html_kpi(&h, "Resultado", b1, "sobre el capital aportado");
    }
    html_kpi_end(&h);

    html_h2(&h, "Posiciones");
    static const char *hdr[] = { "Ticker", "Sector", "Acciones", "Coste medio",
                                 "Precio", "Valor", "Peso", "Latente" };
    html_table_begin(&h, hdr, 8, "llrrrrrr");
    for (size_t i = 0; i < pf->n; i++) {
        const PosView *p = &pf->pos[i];
        html_row_begin(&h);
        html_cell(&h, "%s", p->ticker);
        html_cell(&h, "%s", p->sector[0] ? p->sector : "-");
        html_cell_num(&h, lots_qty(&p->lots), 2, "");
        html_cell_num(&h, (double)lots_avg_cost(&p->lots) / 100.0, 2, "");
        html_cell_num(&h, (double)p->price / 100.0, 2, "");
        html_cell_num(&h, (double)p->market_value / 100.0, 2, "");
        html_cell_pct(&h, p->weight);
        html_cell_num(&h, (double)p->unrealized / 100.0, 2, "");
        html_row_end(&h);
    }
    html_table_end(&h);

    /* Pesos. */
    const char *labels[64];
    double vals[64];
    size_t n = pf->n < 64 ? pf->n : 64;
    for (size_t i = 0; i < n; i++) {
        labels[i] = pf->pos[i].ticker;
        vals[i] = pf->pos[i].weight * 100.0;
    }
    html_bar_chart(&h, "Peso por posicion", labels, vals, n, "%");

    /* Riesgo: contribución y correlaciones. */
    RetSeries *series = ARENA_ARR(a, RetSeries, pf->n);
    double *w = ARENA_ARR(a, double, pf->n);
    size_t *map = ARENA_ARR(a, size_t, pf->n);
    size_t k = 0;
    if (series && w && map) {
        for (size_t i = 0; i < pf->n; i++) {
            Bar *bars = NULL;
            size_t nb = 0;
            if (db_price_load(db, a, pf->pos[i].instrument_id, 0, pf->as_of, &bars, &nb) != OK
                || nb < 120) continue;
            if (ret_build(a, bars, nb, &series[k], NULL) != OK) continue;
            w[k] = pf->pos[i].weight;
            map[k] = i;
            k++;
        }
    }

    if (k >= 2) {
        double wsum = 0;
        for (size_t i = 0; i < k; i++) wsum += w[i];
        if (wsum > 0) for (size_t i = 0; i < k; i++) w[i] /= wsum;

        CovMatrix cov;
        RiskDecomp rd;
        if (cov_build(a, series, k, true, COV_DEFAULT_LOOKBACK, &cov) == OK &&
            cov_risk_decomp(a, &cov, w, &rd) == OK) {

            html_h2(&h, "De donde viene el riesgo");
            html_kpi_begin(&h);
            html_kpi(&h, "Volatilidad", pct_s(rd.port_vol, b1, sizeof b1), "anualizada");
            html_kpi(&h, "En crisis", pct_s(rd.vol_if_stressed, b2, sizeof b2),
                     "si todo se correlacionara a 0,8");
            snprintf(b1, sizeof b1, "%.2f", rd.diversification_ratio);
            html_kpi(&h, "Ratio de diversificacion", b1, "1,00 = no diversifica nada");
            snprintf(b2, sizeof b2, "%.2f", rd.effective_n);
            html_kpi(&h, "Posiciones efectivas", b2, "frente a las reales");
            html_kpi_end(&h);

            static const char *hr3[] = { "Ticker", "Peso", "Contribucion al riesgo",
                                         "Volatilidad propia", "Ratio" };
            html_table_begin(&h, hr3, 5, "lrrrr");
            for (size_t i = 0; i < k; i++) {
                html_row_begin(&h);
                html_cell(&h, "%s", pf->pos[map[i]].ticker);
                html_cell_pct(&h, w[i]);
                html_cell_pct(&h, rd.pct[i]);
                html_cell_pct(&h, cov.vol[i]);
                html_cell_num(&h, w[i] > 0 ? rd.pct[i] / w[i] : NA, 2, "");
                html_row_end(&h);
            }
            html_table_end(&h);

            html_note(&h, "El peso dice cuanto dinero tiene; la contribucion, cuanto riesgo "
                          "aporta. Cuando no coinciden, la cartera no es lo que parece.");

            const char *clabels[64];
            double *rho = ARENA_ARR(a, double, k * k);
            if (rho) {
                for (size_t i = 0; i < k; i++) {
                    clabels[i] = pf->pos[map[i]].ticker;
                    for (size_t j = 0; j < k; j++) rho[i * k + j] = cov_corr(&cov, i, j);
                }
                html_heatmap(&h, "Correlaciones", clabels, rho, k);
                html_p(&h, "Dos posiciones muy correlacionadas son, a efectos de riesgo, "
                           "una sola. Las correlaciones historicas ademas suben hacia 1 justo "
                           "en las crisis, asi que subestiman el riesgo de cola.");
            }
        }
    }

    /* Exposiciones. */
    struct { char key[64]; double w; } sect[32];
    size_t ns = 0;
    for (size_t i = 0; i < pf->n; i++) {
        const char *s = pf->pos[i].sector[0] ? pf->pos[i].sector : "(sin clasificar)";
        size_t j = 0;
        for (; j < ns; j++) if (strcmp(sect[j].key, s) == 0) break;
        if (j == ns && ns < 32) { snprintf(sect[ns].key, 64, "%s", s); sect[ns].w = 0; ns++; }
        if (j < 32) sect[j].w += pf->pos[i].weight * 100.0;
    }
    if (ns) {
        const char *sl[32];
        double sv[32];
        for (size_t i = 0; i < ns; i++) { sl[i] = sect[i].key; sv[i] = sect[i].w; }
        html_bar_chart(&h, "Exposicion por sector", sl, sv, ns, "%");
    }

    html_h2(&h, "Resultado acumulado");
    static const char *hres[] = { "Concepto", "Importe" };
    html_table_begin(&h, hres, 2, "lr");
    struct { const char *l; Cents v; } res[] = {
        { "Coste de adquisicion", pf->cost_basis },
        { "Plusvalia latente", pf->unrealized },
        { "Plusvalia realizada", pf->realized_total },
        { "Dividendos netos", pf->dividends_total },
        { "Comisiones pagadas", pf->fees_total },
        { "Aportado (neto)", pf->contributed },
    };
    for (size_t i = 0; i < sizeof res / sizeof *res; i++) {
        html_row_begin(&h);
        html_cell(&h, "%s", res[i].l);
        html_cell_num(&h, (double)res[i].v / 100.0, 2, " EUR");
        html_row_end(&h);
    }
    html_table_end(&h);

    report_disclaimer(&h);
    html_close(&h);
    return OK;
}

/* -------------------------------------------------------------- backtest --- */

Err report_backtest_html(Arena *a, const BacktestConfig *cfg,
                         const BacktestResult *r, int trials, const char *path)
{
    Html h;
    char d1[12], d2[12], b1[48], b2[48];
    TRY(html_open(&h, path, "Backtest"));

    html_h1(&h, "Backtest");
    html_raw(&h, "<p class=\"sub\">%s .. %s · metodo %s · top %d · rebalanceo cada %d meses</p>\n",
             date_format(r->first, d1, sizeof d1), date_format(r->last, d2, sizeof d2),
             opt_method_name(cfg->method), cfg->top_n, cfg->rebalance_months);

    PerfStats ps, bs;
    if (bt_perf_stats(a, &r->equity, 0.02, &ps) != OK) {
        html_warn(&h, "No se han podido calcular las metricas.");
        html_close(&h);
        return OK;
    }
    bool hasb = r->has_benchmark && bt_perf_stats(a, &r->benchmark, 0.02, &bs) == OK;

    html_kpi_begin(&h);
    html_kpi(&h, "CAGR", pct_s(ps.cagr, b1, sizeof b1),
             hasb ? (snprintf(b2, sizeof b2, "indice %.2f%%", bs.cagr * 100), b2) : NULL);
    snprintf(b1, sizeof b1, "%.2f", ps.sharpe);
    html_kpi(&h, "Sharpe", b1,
             hasb ? (snprintf(b2, sizeof b2, "indice %.2f", bs.sharpe), b2) : NULL);
    html_kpi(&h, "Maximo drawdown", pct_s(ps.max_dd, b1, sizeof b1),
             hasb ? (snprintf(b2, sizeof b2, "indice %.2f%%", bs.max_dd * 100), b2) : NULL);
    snprintf(b1, sizeof b1, "%.1f%%", r->turnover_annual * 100);
    html_kpi(&h, "Rotacion anual", b1, "el enemigo fiscal");
    if (!IS_NA(r->trades.hit_rate_vs_bench)) {
        snprintf(b1, sizeof b1, "%.0f%%", r->trades.hit_rate_vs_bench * 100);
        html_kpi(&h, "Acierto contra el indice", b1, "posiciones que lo batieron");
    }
    Cents fric = r->total_costs + r->total_taxes;
    snprintf(b1, sizeof b1, "%.1f%%", 100.0 * (double)fric / (double)cfg->initial_capital);
    html_kpi(&h, "Friccion total", b1, "sobre el capital inicial");
    html_kpi_end(&h);

    html_line_chart(&h, "Curva de capital (escala logaritmica)",
                    r->equity.d, r->equity.equity,
                    hasb ? r->benchmark.equity : NULL,
                    hasb && r->benchmark.n < r->equity.n ? r->benchmark.n : r->equity.n,
                    "Estrategia", hasb ? "Indice" : NULL, true);

    if (hasb) {
        RelativeStats rs;
        if (bt_relative_stats(a, &r->equity, &r->benchmark, &rs) == OK) {
            if (r->trades.n_closed > 0) {
        const TradeStats *t = &r->trades;
        html_h2(&h, "Cuantas veces acierta");
        html_p(&h, "Una estrategia puede ganar dinero acertando poco, si los aciertos son "
                   "grandes, y perderlo acertando mucho, si los fallos lo son. Por eso "
                   "hacen falta las dos cifras.");
        static const char *th[] = { "Medida", "Valor", "Que significa" };
        html_table_begin(&h, th, 3, "lrl");

        html_row_begin(&h);
        html_cell(&h, "Posiciones cerradas");
        html_cell(&h, "%zu", t->n_closed);
        html_cell(&h, "sobre las que se puede juzgar el modelo");
        html_row_end(&h);

        html_row_begin(&h);
        html_cell(&h, "Acierto en dinero");
        html_cell(&h, "%.0f%%", t->hit_rate * 100.0);
        html_cell(&h, "%zu cerradas en verde, %zu en rojo", t->n_win, t->n_loss);
        html_row_end(&h);

        if (!IS_NA(t->hit_rate_vs_bench)) {
            html_row_begin(&h);
            html_cell(&h, "<b>Acierto contra el indice</b>");
            html_cell(&h, "%.0f%%", t->hit_rate_vs_bench * 100.0);
            html_cell(&h, "%zu lo batieron, %zu no. <b>Esta es la que importa.</b>",
                      t->n_beat_bench, t->n_lag_bench);
            html_row_end(&h);
        }

        html_row_begin(&h);
        html_cell(&h, "Ganancia media del acierto");
        html_cell_pct(&h, t->avg_win);
        html_cell(&h, "cuanto se gana cuando sale bien");
        html_row_end(&h);

        html_row_begin(&h);
        html_cell(&h, "Perdida media del fallo");
        html_cell_pct(&h, IS_NA(t->avg_loss) ? NA : -t->avg_loss);
        html_cell(&h, "cuanto se pierde cuando sale mal");
        html_row_end(&h);

        if (!IS_NA(t->profit_factor)) {
            html_row_begin(&h);
            html_cell(&h, "Factor de beneficio");
            html_cell_num(&h, t->profit_factor, 2, "");
            html_cell(&h, "ganancias entre perdidas; por debajo de 1 destruye dinero");
            html_row_end(&h);
        }

        html_row_begin(&h);
        html_cell(&h, "Resultado medio por operacion");
        html_cell_pct(&h, t->expectancy);
        html_cell(&h, "lo que deja de media cada decision cerrada");
        html_row_end(&h);

        html_row_begin(&h);
        html_cell(&h, "Tiempo medio en cartera");
        html_cell(&h, "%.0f dias", t->avg_hold_days);
        html_cell(&h, "cuanto dura una idea antes de cerrarse");
        html_row_end(&h);
        html_table_end(&h);

        html_note(&h, "El acierto en dinero engana: ganar un 5%% mientras el indice subia "
                      "un 20%% cuenta como acierto y fue una mala decision. Por debajo del "
                      "50%% de acierto CONTRA EL INDICE, el modelo esta restando.");
    }

    html_h2(&h, "Contra el indice (comprarlo y no tocarlo)");
            static const char *hc[] = { "Metrica", "Estrategia", "Indice" };
            html_table_begin(&h, hc, 3, "lrr");
            struct { const char *l; double s, b; bool pct; } cmp[] = {
                { "CAGR", ps.cagr, bs.cagr, true },
                { "Volatilidad", ps.volatility, bs.volatility, true },
                { "Sharpe", ps.sharpe, bs.sharpe, false },
                { "Sortino", ps.sortino, bs.sortino, false },
                { "Maximo drawdown", ps.max_dd, bs.max_dd, true },
                { "Mejor anio", ps.best_year, bs.best_year, true },
                { "Peor anio", ps.worst_year, bs.worst_year, true },
            };
            for (size_t i = 0; i < sizeof cmp / sizeof *cmp; i++) {
                html_row_begin(&h);
                html_cell(&h, "%s", cmp[i].l);
                if (cmp[i].pct) { html_cell_pct(&h, cmp[i].s); html_cell_pct(&h, cmp[i].b); }
                else { html_cell_num(&h, cmp[i].s, 2, ""); html_cell_num(&h, cmp[i].b, 2, ""); }
                html_row_end(&h);
            }
            html_table_end(&h);

            html_kpi_begin(&h);
            html_kpi(&h, "Exceso anual", pct_s(rs.excess_cagr, b1, sizeof b1), NULL);
            html_kpi(&h, "Tracking error", pct_s(rs.tracking_error, b2, sizeof b2), NULL);
            snprintf(b1, sizeof b1, "%.2f", rs.information_ratio);
            html_kpi(&h, "Information ratio", b1, "el ratio que importa en gestion activa");
            snprintf(b2, sizeof b2, "%.2f", rs.beta);
            html_kpi(&h, "Beta", b2, NULL);
            html_kpi_end(&h);

            if (!IS_NA(rs.excess_cagr) && rs.excess_cagr <= 0)
                html_warn(&h, "La estrategia NO bate al indice. Este es un resultado valido y "
                              "util: le ahorra anios de comisiones e impuestos.");
            else if (rs.excess_cagr > 0.05)
                html_warn(&h, "Exceso por encima de 5 puntos anuales: DESCONFIE. Revise el "
                              "survivorship bias y las fugas de futuro antes de creerselo.");
        }
    }

    /* Año a año. */
    YearReturn *yr = NULL, *by = NULL;
    size_t ny = 0, nby = 0;
    if (bt_yearly_returns(a, &r->equity, &yr, &ny) == OK && ny) {
        if (hasb) bt_yearly_returns(a, &r->benchmark, &by, &nby);

        int *years = ARENA_ARR(a, int, ny);
        double *v1 = ARENA_ARR(a, double, ny);
        double *v2 = ARENA_ARR(a, double, ny);
        if (years && v1 && v2) {
            for (size_t i = 0; i < ny; i++) {
                years[i] = yr[i].year;
                v1[i] = yr[i].ret * 100.0;
                v2[i] = NA;
                for (size_t j = 0; j < nby; j++)
                    if (by[j].year == yr[i].year) v2[i] = by[j].ret * 100.0;
            }
            html_year_bars(&h, "Rentabilidad por anio (%)", years, v1,
                           nby ? v2 : NULL, ny, "Estrategia", "Indice");
        }
    }

    html_h2(&h, "Costes reales");
    static const char *hco[] = { "Concepto", "Importe" };
    html_table_begin(&h, hco, 2, "lr");
    html_row_begin(&h); html_cell(&h, "Operaciones");
    html_cell(&h, "%zu (%zu compras, %zu ventas)", r->n_trades, r->n_buys, r->n_sells);
    html_row_end(&h);
    html_row_begin(&h); html_cell(&h, "Comisiones y spread");
    html_cell_num(&h, (double)r->total_costs / 100.0, 2, " EUR"); html_row_end(&h);
    html_row_begin(&h); html_cell(&h, "Impuestos pagados");
    html_cell_num(&h, (double)r->total_taxes / 100.0, 2, " EUR"); html_row_end(&h);
    html_row_begin(&h); html_cell(&h, "Friccion total");
    html_cell_num(&h, (double)fric / 100.0, 2, " EUR"); html_row_end(&h);
    html_table_end(&h);

    html_h2(&h, "Honestidad estadistica");
    double dsr = bt_deflated_sharpe(ps.sharpe, r->equity.n, (size_t)trials,
                                    ps.skew, ps.kurtosis);
    html_p(&h, "Backtests lanzados hasta ahora: %d. Sharpe observado %.2f "
               "(asimetria %.2f, curtosis %.1f). Deflated Sharpe: %s.",
           trials, ps.sharpe, ps.skew, ps.kurtosis, pct_s(dsr, b1, sizeof b1));
    if (!IS_NA(dsr) && dsr < 0.95)
        html_warn(&h, "Deflated Sharpe por debajo del 95%: el Sharpe observado NO es "
                      "distinguible de lo que saldria por azar habiendo probado tantas "
                      "configuraciones.");

    html_h2(&h, "Limitaciones de este backtest");
    html_warn(&h, "SURVIVORSHIP BIAS: el universo son empresas que HOY siguen cotizando. "
                  "Las que quebraron o fueron opadas no estan. Esto infla el resultado entre "
                  "1 y 4 puntos anuales y no se arregla con codigo, sino con un dataset que "
                  "incluya deslistadas.");
    html_p(&h, "El universo tampoco es point-in-time: usa los tickers cargados hoy, no los "
               "que componian el indice en cada fecha. Y cualquier parametro ajustado mirando "
               "este resultado esta sobreajustado por construccion.");
    html_note(&h, "Mientras eso siga asi, este backtest sirve para DESCARTAR estrategias malas, "
                  "no para confirmar que una es buena.");

    report_disclaimer(&h);
    html_close(&h);
    return OK;
}

/* ------------------------------------------------------------ rebalanceo --- */

Err report_rebalance_html(Arena *a, const RebalancePlan *plan,
                          const RebalanceRules *rules, OptMethod method,
                          Cents new_cash, Date as_of, const char *path)
{
    (void)a;
    Html h;
    char d1[12], b1[48];
    TRY(html_open(&h, path, "Plan de rebalanceo"));

    html_h1(&h, "Plan de rebalanceo");
    html_raw(&h, "<p class=\"sub\">%s · metodo %s · dinero nuevo %.2f EUR</p>\n",
             as_of ? date_format(as_of, d1, sizeof d1) : "hoy",
             opt_method_name(method), (double)new_cash / 100.0);

    size_t acted = 0;
    for (size_t i = 0; i < plan->n; i++) if (plan->order[i].action != ACT_HOLD) acted++;

    html_kpi_begin(&h);
    snprintf(b1, sizeof b1, "%zu", plan->n_buys);
    html_kpi(&h, "Compras", b1, NULL);
    snprintf(b1, sizeof b1, "%zu", plan->n_sells);
    html_kpi(&h, "Ventas", b1, NULL);
    snprintf(b1, sizeof b1, "%.2f", (double)plan->total_tax / 100.0);
    html_kpi(&h, "Impuestos", b1, "EUR a pagar si ejecuta");
    snprintf(b1, sizeof b1, "%.1f%%", plan->turnover * 100.0);
    html_kpi(&h, "Rotacion", b1, "de la cartera");
    html_kpi_end(&h);

    if (acted == 0) {
        html_note(&h, "Ninguna orden. La cartera esta dentro de bandas: no tocar nada tambien "
                      "es una decision, y normalmente la correcta.");
    } else {
        html_h2(&h, "Ordenes propuestas");
        static const char *hdr[] = { "Ticker", "Accion", "Acciones", "Precio", "Importe",
                                     "Comision", "Impuesto", "Peso actual", "Peso objetivo",
                                     "Motivo" };
        html_table_begin(&h, hdr, 10, "llrrrrrrrl");
        for (size_t i = 0; i < plan->n; i++) {
            const Order *o = &plan->order[i];
            if (o->action == ACT_HOLD) continue;
            html_row_begin(&h);
            html_cell(&h, "%s", o->ticker);
            html_cell_tag(&h, action_name(o->action),
                          (o->action == ACT_BUY || o->action == ACT_ADD) ? "ok" : "warn");
            html_cell_num(&h, o->qty, 0, "");
            html_cell_num(&h, (double)o->price / 100.0, 2, "");
            html_cell_num(&h, (double)o->value / 100.0, 2, "");
            html_cell_num(&h, (double)o->commission / 100.0, 2, "");
            html_cell_num(&h, (double)o->tax_cost / 100.0, 2, "");
            html_cell_pct(&h, o->w_current);
            html_cell_pct(&h, o->w_target);
            html_cell(&h, "%s", o->reason);
            html_row_end(&h);
        }
        html_table_end(&h);
    }

    if (plan->sells_suppressed) {
        html_h2(&h, "Ventas descartadas por coste");
        html_p(&h, "%zu posiciones estan por encima de su peso objetivo pero NO se venden: "
                   "el impuesto y las comisiones superan a la mejora esperada.",
               plan->n_suppressed);
        static const char *hs[] = { "Ticker", "Motivo" };
        html_table_begin(&h, hs, 2, "ll");
        for (size_t i = 0; i < plan->n; i++) {
            const Order *o = &plan->order[i];
            if (o->action != ACT_HOLD || !strstr(o->reason, "costaria")) continue;
            html_row_begin(&h);
            html_cell(&h, "%s", o->ticker);
            html_cell(&h, "%s", o->reason);
            html_row_end(&h);
        }
        html_table_end(&h);
        html_note(&h, "Esto no es un fallo del modelo: es el modelo funcionando. Con un tipo "
                      "marginal del 21%, la mayoria de rotaciones que propone un score no "
                      "llegan a compensar lo que cuestan.");
    }

    if (plan->turnover > 0.30)
        html_warn(&h, "Rotacion por encima del 30%: revise si el modelo se esta persiguiendo "
                      "a si mismo. La rotacion alta es el enemigo fiscal.");

    html_p(&h, "Bandas aplicadas: %.1f puntos porcentuales Y %.0f%% relativo. "
               "Histeresis: se entra por el percentil %.0f y se sale por el %.0f.",
           rules->band_absolute * 100, rules->band_relative * 100,
           rules->enter_percentile * 100, rules->exit_percentile * 100);

    html_warn(&h, "Son ordenes PROPUESTAS por un modelo. Revise cada una antes de ejecutar "
                  "nada. El sistema no ejecuta ordenes ni se conecta a ningun broker.");
    report_disclaimer(&h);
    html_close(&h);
    return OK;
}

/* --- Recomendaciones ------------------------------------------------------ */

static const char *adv_tag(AdviceKind k)
{
    switch (k) {
    case ADV_BUY: case ADV_ADD:    return "ok";
    case ADV_SELL: case ADV_AVOID: return "bad";
    case ADV_TRIM: case ADV_WATCH: return "warn";
    default:                       return "";
    }
}

/* Barras de percentil para los cinco sub-scores. Un número suelto ("valoración
 * 0,72") no dice nada; cinco barras una encima de otra se leen de un vistazo,
 * que es justamente lo que falla en una ficha de datos. */
static void subscore_bars(Html *h, const Advice *ad)
{
    static const char *names[5] = { "Valoracion", "Calidad", "Momentum",
                                    "Baja vol.", "Crecimiento" };
    const double v[5] = { ad->value, ad->quality, ad->momentum, ad->lowvol, ad->growth };
    html_raw(h, "<div class=\"subs\">");
    for (int i = 0; i < 5; i++) {
        bool na = IS_NA(v[i]);
        int pct = na ? 0 : (int)(v[i] * 100.0 + 0.5);
        const char *col = na ? "#ccc"
                        : pct >= 60 ? "var(--good)"
                        : pct >= 40 ? "var(--accent2)" : "var(--bad)";
        html_raw(h, "<div class=\"sub\"><span class=\"sl\">%s</span>"
                    "<span class=\"sbar\"><i style=\"width:%d%%;background:%s\"></i></span>"
                    "<span class=\"sv\">%s</span></div>",
                 names[i], pct, col, na ? "n/d" : "");
        if (!na) html_raw(h, "");
    }
    html_raw(h, "</div>\n");
}

Err report_advice_html(Arena *a, const AdviceReport *ar, Cents new_cash, const char *path)
{
    (void)a;
    Html h;
    TRY(html_open(&h, path, "Recomendaciones"));

    html_raw(&h, "<style>"
        ".subs{margin:12px 0}"
        ".sub{display:flex;align-items:center;gap:9px;margin:3px 0;font-size:13px}"
        ".sl{width:96px;color:var(--dim)}"
        ".sbar{flex:0 0 200px;height:8px;background:#ececea;border-radius:4px;overflow:hidden}"
        ".sbar i{display:block;height:100%%}"
        ".sv{color:var(--dim);font-size:12px}"
        ".card{background:#fff;border:1px solid var(--line);border-radius:8px;"
        "padding:18px 22px;margin:16px 0}"
        ".card h3{margin:0 0 2px;font-size:17px}"
        ".sub2{color:var(--dim);font-size:13px;margin-bottom:10px}"
        ".head{font-size:15px;margin:9px 0 13px}"
        ".pc{display:flex;gap:26px;flex-wrap:wrap}"
        ".pc ul{margin:4px 0;padding-left:18px;font-size:13.5px}"
        ".pc li{margin:5px 0}"
        ".pro li::marker{color:var(--good)}"
        ".con li::marker{color:var(--bad)}"
        ".pc h4{font-size:12px;letter-spacing:.06em;text-transform:uppercase;"
        "color:var(--dim);margin:0}"
        "</style>\n");

    html_h1(&h, "Que hacer con tu dinero");
    html_p(&h, "%s", ar->portfolio_headline);

    char b[64];
    html_kpi_begin(&h);
    snprintf(b, sizeof b, "%zu", ar->n_buy + ar->n_add);
    html_kpi(&h, "Comprar o ampliar", b, "entradas y refuerzos");
    snprintf(b, sizeof b, "%zu", ar->n_trim + ar->n_sell);
    html_kpi(&h, "Recortar o vender", b, "ajustes y salidas");
    snprintf(b, sizeof b, "%zu", ar->n_hold);
    html_kpi(&h, "Mantener", b, "ya estan en su sitio");
    snprintf(b, sizeof b, "%.2f", (double)ar->cash_to_deploy / 100.0);
    /* Incluye el producto de las ventas propuestas, no sólo la aportación: si
     * pusiera "aportacion nueva" a secas, el numero no cuadraria con lo que el
     * usuario ha escrito. */
    html_kpi(&h, "Efectivo a desplegar (EUR)", b,
             new_cash > 0 ? "aportacion + ventas propuestas" : "liquidez + ventas propuestas");
    if (!IS_NA(ar->current_vol)) {
        snprintf(b, sizeof b, "%.1f%%", ar->current_vol * 100.0);
        html_kpi(&h, "Volatilidad actual", b, "anualizada");
    }
    if (!IS_NA(ar->target_vol)) {
        snprintf(b, sizeof b, "%.1f%%", ar->target_vol * 100.0);
        html_kpi(&h, "Volatilidad objetivo", b, "cartera propuesta");
    }
    html_kpi_end(&h);

    if (ar->n_notes > 0) {
        html_h2(&h, "Lo primero: la cartera en conjunto");
        html_p(&h, "Elegir bien cada valor no sirve de nada si el resultado es una cartera "
                   "concentrada. Esto es lo que hay que mirar antes que ninguna orden:");
        for (int i = 0; i < ar->n_notes; i++)
            html_note(&h, "%s", ar->portfolio_notes[i]);
    }

    if (ar->has_core && ar->core.n_recommended > 0) {
        html_h2(&h, "Primero: el nucleo");
        html_p(&h, "%s", ar->core.rationale);
        for (size_t i = 0; i < ar->core.n; i++) {
            const CoreFund *f = &ar->core.fund[i];
            if (!f->recommended) continue;
            html_raw(&h, "<div class=\"card\">");
            html_raw(&h, "<h3>");
            html_text(&h, f->ticker);
            html_raw(&h, " &mdash; ");
            html_text(&h, f->name);
            html_raw(&h, "</h3>");
            html_raw(&h, "<div class=\"sub2\">%.0f%% de la cartera &middot; coste %.2f%% "
                         "anual &middot; %d anios de historia</div>",
                     f->weight_target * 100.0,
                     IS_NA(f->expense_ratio) ? 0.0 : f->expense_ratio * 100.0, f->years);
            html_raw(&h, "<span class=\"tag ok\">NUCLEO</span>");
            html_raw(&h, "<div class=\"head\">");
            html_text(&h, f->headline);
            html_raw(&h, "</div>");
            if (f->amount > 0)
                html_p(&h, "<b>Comprar:</b> %.0f participaciones a %.2f EUR = %.2f EUR.",
                       f->qty, (double)f->price / 100.0, (double)f->amount / 100.0);
            html_raw(&h, "<div class=\"pc\">");
            if (f->n_pros > 0) {
                html_raw(&h, "<div style=\"flex:1 1 320px\"><h4>A favor</h4><ul class=\"pro\">");
                for (int j = 0; j < f->n_pros; j++) {
                    html_raw(&h, "<li>"); html_text(&h, f->pros[j]); html_raw(&h, "</li>");
                }
                html_raw(&h, "</ul></div>");
            }
            if (f->n_cons > 0) {
                html_raw(&h, "<div style=\"flex:1 1 320px\"><h4>En contra</h4><ul class=\"con\">");
                for (int j = 0; j < f->n_cons; j++) {
                    html_raw(&h, "<li>"); html_text(&h, f->cons[j]); html_raw(&h, "</li>");
                }
                html_raw(&h, "</ul></div>");
            }
            html_raw(&h, "</div></div>\n");
        }

        /* Las alternativas descartadas, con su motivo: el "por que no" es tan
         * informativo como el "por que si", y evita que el usuario se pregunte
         * si el sistema ha mirado su fondo favorito. */
        html_h2(&h, "Los demas fondos, y por que no son el nucleo");
        static const char *fh[] = { "Ticker", "Que es", "Papel", "Coste anual",
                                    "Rent. anual", "Peor caida", "Anios" };
        html_table_begin(&h, fh, 7, "lllrrrr");
        for (size_t i = 0; i < ar->core.n; i++) {
            const CoreFund *f = &ar->core.fund[i];
            if (f->recommended) continue;
            html_row_begin(&h);
            html_cell(&h, "%s", f->ticker);
            html_cell(&h, "%s", f->name);
            html_cell(&h, "%s", f->role[0] ? f->role : "-");
            if (IS_NA(f->expense_ratio)) html_cell(&h, "n/d");
            else html_cell_num(&h, f->expense_ratio * 100.0, 2, "%");
            html_cell_pct(&h, f->cagr);
            html_cell_pct(&h, f->max_dd);
            html_cell(&h, "%d", f->years);
            html_row_end(&h);
        }
        html_table_end(&h);
        html_note(&h, "Dos fondos que replican el mismo indice son el MISMO producto con "
                      "distinta factura. Por eso, dentro de cada papel, el criterio es el "
                      "coste: es lo unico que se conoce con certeza por adelantado.");
    }

    html_h2(&h, "Resumen de acciones");
    static const char *hs[] = { "Que hacer", "Ticker", "Empresa", "Sector",
                                "Conviccion", "Peso actual", "Peso objetivo", "Importe" };
    html_table_begin(&h, hs, 8, "llllrrrr");
    for (size_t i = 0; i < ar->n; i++) {
        const Advice *ad = &ar->item[i];
        html_row_begin(&h);
        html_cell_tag(&h, advice_kind_name(ad->kind), adv_tag(ad->kind));
        html_cell(&h, "%s", ad->ticker);   /* html_cell escapa: aqui no cabe un <a> */
        html_cell(&h, "%s", ad->name);
        html_cell(&h, "%s", ad->sector[0] ? ad->sector : "-");
        html_cell(&h, "%d", ad->conviction);
        html_cell_num(&h, ad->weight_now * 100.0, 1, "%");
        html_cell_num(&h, ad->weight_target * 100.0, 1, "%");
        if (ad->amount > 0) html_cell_num(&h, (double)ad->amount / 100.0, 2, "");
        else                html_cell(&h, "-");
        html_row_end(&h);
    }
    html_table_end(&h);

    html_h2(&h, "El argumento de cada una");
    html_p(&h, "Todos los percentiles estan calculados DENTRO del sector de cada empresa. "
               "Un EV/EBIT de 8x es caro en un banco y barato en software: compararlo "
               "contra el mercado entero no diria nada.");

    for (size_t i = 0; i < ar->n; i++) {
        const Advice *ad = &ar->item[i];
        html_raw(&h, "<div class=\"card\" id=\"t%zu\">", i);
        html_raw(&h, "<h3>");
        html_text(&h, ad->ticker);
        html_raw(&h, " &mdash; ");
        html_text(&h, ad->name);
        html_raw(&h, "</h3>");
        html_raw(&h, "<div class=\"sub2\">%s &middot; puesto %d del universo "
                     "&middot; conviccion %d/100</div>",
                 ad->sector[0] ? ad->sector : "sin sector", ad->rank, ad->conviction);
        html_raw(&h, "<span class=\"tag %s\">", adv_tag(ad->kind));
        html_text(&h, advice_kind_name(ad->kind));
        html_raw(&h, "</span>");
        html_raw(&h, "<div class=\"head\">");
        html_text(&h, ad->headline);
        html_raw(&h, "</div>");

        if (ad->amount > 0)
            html_p(&h, "<b>Operacion sugerida:</b> %.0f acciones a %.2f EUR = %.2f EUR.",
                   ad->qty, (double)ad->price / 100.0, (double)ad->amount / 100.0);
        if (ad->tax_if_sold > 0)
            html_p(&h, "<b>Impuesto si vendes:</b> %.2f EUR, calculado sobre los lotes FIFO. "
                       "En Espana no puedes elegir que lote vendes, asi que una venta "
                       "parcial realiza siempre la plusvalia mas antigua.",
                   (double)ad->tax_if_sold / 100.0);

        html_raw(&h, "<div class=\"pc\">");
        if (ad->n_pros > 0) {
            html_raw(&h, "<div style=\"flex:1 1 320px\"><h4>A favor</h4><ul class=\"pro\">");
            for (int j = 0; j < ad->n_pros; j++) {
                html_raw(&h, "<li>");
                html_text(&h, ad->pros[j]);
                html_raw(&h, "</li>");
            }
            html_raw(&h, "</ul></div>");
        }
        if (ad->n_cons > 0) {
            html_raw(&h, "<div style=\"flex:1 1 320px\"><h4>En contra</h4><ul class=\"con\">");
            for (int j = 0; j < ad->n_cons; j++) {
                html_raw(&h, "<li>");
                html_text(&h, ad->cons[j]);
                html_raw(&h, "</li>");
            }
            html_raw(&h, "</ul></div>");
        }
        html_raw(&h, "</div>");

        subscore_bars(&h, ad);

        html_raw(&h, "<table><tr><th>Dato</th><th class=\"r\">Empresa</th>"
                     "<th class=\"r\">Mediana del sector</th></tr>");
        if (!IS_NA(ad->ev_ebit))
            html_raw(&h, "<tr><td>EV/EBIT</td><td class=\"r\">%.1fx</td>"
                         "<td class=\"r\">%.1fx</td></tr>",
                     ad->ev_ebit, ad->ev_ebit_sector);
        if (!IS_NA(ad->roic))
            html_raw(&h, "<tr><td>ROIC</td><td class=\"r\">%.1f%%</td>"
                         "<td class=\"r\">%.1f%%</td></tr>",
                     ad->roic * 100.0, ad->roic_sector * 100.0);
        if (!IS_NA(ad->fcf_yield))
            html_raw(&h, "<tr><td>Rentabilidad del flujo de caja libre</td>"
                         "<td class=\"r\">%.1f%%</td><td class=\"r\">-</td></tr>",
                     ad->fcf_yield * 100.0);
        if (!IS_NA(ad->oper_margin))
            html_raw(&h, "<tr><td>Margen operativo</td><td class=\"r\">%.1f%%</td>"
                         "<td class=\"r\">-</td></tr>", ad->oper_margin * 100.0);
        if (!IS_NA(ad->revenue_cagr_5))
            html_raw(&h, "<tr><td>Crecimiento de ventas (5 anios)</td>"
                         "<td class=\"r\">%.1f%%</td><td class=\"r\">-</td></tr>",
                     ad->revenue_cagr_5 * 100.0);
        if (!IS_NA(ad->mom_12_1))
            html_raw(&h, "<tr><td>Momentum 12-1 meses</td><td class=\"r\">%+.1f%%</td>"
                         "<td class=\"r\">-</td></tr>", ad->mom_12_1 * 100.0);
        if (!IS_NA(ad->volatility))
            html_raw(&h, "<tr><td>Volatilidad anualizada</td><td class=\"r\">%.1f%%</td>"
                         "<td class=\"r\">-</td></tr>", ad->volatility * 100.0);
        if (ad->f_score >= 0)
            html_raw(&h, "<tr><td>Piotroski F-Score</td><td class=\"r\">%d/9</td>"
                         "<td class=\"r\">-</td></tr>", ad->f_score);
        html_raw(&h, "</table></div>\n");
    }

    html_warn(&h, "Estas son PROPUESTAS de un modelo cuantitativo, no ordenes ni "
                  "asesoramiento. El sistema no conoce tu horizonte, tu situacion fiscal "
                  "completa ni lo que de verdad aguantarias en una caida del 40%. Revisa "
                  "cada idea por tu cuenta antes de ejecutar nada.");
    report_disclaimer(&h);
    html_close(&h);
    return OK;
}
