/* fundamentals.h — de hechos XBRL sueltos a estados financieros utilizables.
 *
 * Tres cosas que hace y que no son obvias:
 *
 * 1. ALINEA. Los hechos vienen concepto a concepto; aquí se cruzan por fecha
 *    de cierre para tener ejercicios y trimestres completos.
 *
 * 2. DERIVA EL Q4. EDGAR nunca publica el cuarto trimestre como periodo suelto:
 *    el 10-K informa del año entero. Sin derivarlo (FY menos los tres primeros
 *    trimestres) toda serie trimestral tiene un agujero de uno de cada cuatro.
 *
 * 3. CONSTRUYE EL TTM. Los últimos doce meses son la base correcta para
 *    valorar: usar el último ejercicio cerrado puede significar mirar datos de
 *    hace catorce meses. Flujos = suma de 4 trimestres; saldos = último dato.
 *
 * Todo respeta el point-in-time: nada que se publicara después de `as_of`. */
#ifndef INVEST_FUNDAMENTALS_H
#define INVEST_FUNDAMENTALS_H

#include "../core/mem.h"
#include "../data/db.h"

/* Un periodo con todos los conceptos alineados. NaN = dato no disponible. */
typedef struct {
    Date   period_end;
    Date   period_start;   /* DATE_INVALID en saldos de balance */
    Date   filed;          /* la más tardía de los conceptos del periodo */
    char   ptype;

    /* Cuenta de resultados */
    double revenue, cogs, gross_profit, rnd, sga, opex, ebit;
    double interest_expense, pretax_income, tax_expense, net_income;
    double eps_basic, eps_diluted, shares_basic, shares_diluted;

    /* Balance */
    double assets, current_assets, cash, short_term_inv, receivables, inventory;
    double ppe_net, goodwill, intangibles;
    double liabilities, current_liabilities, debt_current, debt_noncurrent;
    double equity, minority_interest, retained_earnings, shares_outstanding;

    /* Flujo de caja */
    double cfo, cfi, cff, capex, dep_amort, sbc;
    double dividends_paid, buybacks, stock_issued;
} FinPeriod;

typedef struct {
    Date       as_of;
    FinPeriod *ann;      size_t n_ann;    /* ejercicios, ascendente */
    FinPeriod *qtr;      size_t n_qtr;    /* trimestres con Q4 derivado */
    FinPeriod  ttm;      bool   has_ttm;
    size_t     q4_derived;    /* Q4 reconstruidos desde el ejercicio */
    size_t     ytd_derived;   /* trimestres recuperados de los acumulados */
} Fin;

/* Carga y alinea todo lo publicado hasta `as_of` (0 = todo lo conocido hoy). */
Err fin_load(Arena *a, Db *db, int64_t instrument_id, Date as_of, Fin *out);

/* Métricas derivadas de un periodo. `prev` da los saldos de apertura para las
 * medias (ROE, ROA, rotación); puede ser NULL, y entonces se usan saldos de
 * cierre y se marca en `used_avg`. */
typedef struct {
    /* Márgenes */
    double gross_margin, oper_margin, net_margin, fcf_margin, ebitda_margin;
    /* Rentabilidad */
    double roe, roa, roic, roic_ex_goodwill, gross_profitability;
    double nopat, tax_rate, invested_capital;
    /* Caja */
    double ebitda, fcf, fcf_ex_sbc, owner_earnings, cash_conversion, accruals;
    /* Solvencia */
    double total_debt, net_debt, net_debt_ebitda, interest_coverage;
    double current_ratio, debt_to_equity, equity_ratio;
    /* Eficiencia y accionista */
    double asset_turnover, dilution_1y, shareholder_payout;
    bool   used_avg;
} FinMetrics;

void fin_metrics(const FinPeriod *p, const FinPeriod *prev, FinMetrics *out);

/* Crecimiento sobre la serie anual: CAGR a n años y consistencia (R² de la
 * regresión log-lineal). Devuelve NaN si no hay historia suficiente. */
typedef struct {
    double revenue_cagr_3, revenue_cagr_5, revenue_cagr_10;
    double ebit_cagr_5, fcf_cagr_5, eps_cagr_5, equity_cagr_5;
    double revenue_trend_r2;   /* 1 = crecimiento como un reloj */
    double revenue_growth_fit; /* tasa implícita de la regresión */
} FinGrowth;

void fin_growth(const Fin *f, FinGrowth *out);

/* Periodo base para valorar: el TTM si esta COMPLETO, y si no el ultimo
 * ejercicio cerrado.
 *
 * Un TTM al que le falte el EBIT o el CFO porque un trimestre no publico una
 * partida produce ratios a medias y huecos que se propagan hasta el score. Es
 * preferible un ejercicio cerrado y coherente, aunque sea mas antiguo, que un
 * TTM con agujeros: los numeros de un mismo informe tienen que venir todos del
 * mismo sitio. `used_ttm` dice cual se ha usado, para poder mostrarlo. */
const FinPeriod *fin_base(const Fin *f, bool *used_ttm);

/* Acceso por nombre de concepto, para la CLI y los informes. */
double fin_field(const FinPeriod *p, const char *concept);

#endif
