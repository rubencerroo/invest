/* Tests de analytics/: estadística, métricas fundamentales, scores y valoración.
 *
 * Los valores de referencia están calculados a mano en los comentarios. Es la
 * única forma de detectar el bug peligroso de este dominio: el que no revienta
 * nada y devuelve un número plausible y equivocado. */
#include "test_util.h"

#include "../src/analytics/fundamentals.h"
#include "../src/analytics/scores.h"
#include "../src/analytics/stats.h"
#include "../src/analytics/valuation.h"

#include <stdlib.h>

#define NA_D (0.0 / 0.0)

static void test_stats(void)
{
    double scratch[16];

    TCASE("stats: los NaN se ignoran, no se cuentan como cero");
    double x[] = { 1.0, 2.0, NA_D, 4.0, 5.0 };
    CHECK_EQ_I(nan_count(x, 5), 4);
    CHECK_NEAR(nan_sum(x, 5), 12.0, 1e-12);
    CHECK_NEAR(nan_mean(x, 5), 3.0, 1e-12);      /* 12/4, NO 12/5 */
    CHECK_NEAR(nan_min(x, 5), 1.0, 1e-12);
    CHECK_NEAR(nan_max(x, 5), 5.0, 1e-12);

    TCASE("stats: todo NaN devuelve NaN, no 0");
    double allna[] = { NA_D, NA_D };
    CHECK(IS_NA(nan_mean(allna, 2)));
    CHECK(IS_NA(nan_sum(allna, 2)));
    CHECK(IS_NA(nan_min(allna, 2)));
    CHECK(IS_NA(nan_stdev(allna, 2)));
    CHECK(IS_NA(nan_median(allna, 2, scratch)));

    TCASE("stats: desviacion tipica muestral");
    /* {2,4,4,4,5,5,7,9}: media 5, sum sq dev 32, var muestral 32/7 = 4.5714 */
    double s[] = { 2, 4, 4, 4, 5, 5, 7, 9 };
    CHECK_NEAR(nan_mean(s, 8), 5.0, 1e-12);
    CHECK_NEAR(nan_stdev(s, 8), 2.13809, 1e-5);
    double one[] = { 3.0 };
    CHECK(IS_NA(nan_stdev(one, 1)));             /* n=1 no tiene dispersion */

    TCASE("stats: percentiles y mediana");
    double p[] = { 1, 2, 3, 4, 5 };
    CHECK_NEAR(nan_median(p, 5, scratch), 3.0, 1e-12);
    CHECK_NEAR(nan_percentile(p, 5, 0.0, scratch), 1.0, 1e-12);
    CHECK_NEAR(nan_percentile(p, 5, 1.0, scratch), 5.0, 1e-12);
    CHECK_NEAR(nan_percentile(p, 5, 0.25, scratch), 2.0, 1e-12);
    double p4[] = { 1, 2, 3, 4 };
    CHECK_NEAR(nan_median(p4, 4, scratch), 2.5, 1e-12);   /* interpolado */

    TCASE("stats: MAD es robusta a un outlier salvaje");
    /* {1,2,3,4,5}: mediana 3, desviaciones {2,1,0,1,2}, mediana 1 -> 1.4826 */
    CHECK_NEAR(nan_mad(p, 5, scratch), 1.4826, 1e-4);
    double out[] = { 1, 2, 3, 4, 1000 };
    CHECK_NEAR(nan_mad(out, 5, scratch), 1.4826, 1e-4);   /* la MAD ni se inmuta */
    CHECK(nan_stdev(out, 5) > 400.0);                     /* la sigma se dispara */

    TCASE("stats: winsorize recorta sin eliminar");
    double w[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 100 };
    winsorize(w, 10, 0.1, scratch);
    CHECK_EQ_I(10, 10);
    CHECK(w[9] < 100.0);                          /* el outlier se ha recortado */
    CHECK_NEAR(w[0], 1.9, 1e-9);                  /* percentil 10 */

    TCASE("stats: CAGR");
    /* 100 -> 200 en 5 anios = 2^(1/5)-1 = 14.8698% */
    CHECK_NEAR(cagr(100, 200, 5), 0.148698, 1e-6);
    CHECK_NEAR(cagr(100, 100, 5), 0.0, 1e-12);
    CHECK_NEAR(cagr(100, 50, 1), -0.5, 1e-12);
    /* Desde base negativa o cero el crecimiento compuesto no existe: NaN, no 0. */
    CHECK(IS_NA(cagr(-10, 100, 5)));
    CHECK(IS_NA(cagr(0, 100, 5)));
    CHECK(IS_NA(cagr(100, -50, 5)));
    CHECK(IS_NA(cagr(100, 200, 0)));

    TCASE("stats: regresion lineal exacta");
    double rx[] = { 0, 1, 2, 3, 4 };
    double ry[] = { 1, 3, 5, 7, 9 };             /* y = 1 + 2x, ajuste perfecto */
    double slope = 0, icpt = 0, r2 = 0;
    CHECK(linreg(rx, ry, 5, &slope, &icpt, &r2));
    CHECK_NEAR(slope, 2.0, 1e-12);
    CHECK_NEAR(icpt, 1.0, 1e-12);
    CHECK_NEAR(r2, 1.0, 1e-12);
    CHECK(!linreg(rx, ry, 2, &slope, &icpt, &r2));   /* datos insuficientes */

    TCASE("stats: tendencia logaritmica = crecimiento consistente");
    double grow[] = { 100, 110, 121, 133.1, 146.41 };   /* exactamente 10% anual */
    double g = 0;
    CHECK(log_trend(grow, 5, &g, &r2));
    CHECK_NEAR(g, 0.10, 1e-9);
    CHECK_NEAR(r2, 1.0, 1e-9);

    /* Mismo punto de partida y llegada, pero a trompicones: el CAGR es igual y
     * el R2 mucho peor. Esto es exactamente lo que queremos poder distinguir. */
    double bumpy[] = { 100, 180, 70, 200, 146.41 };
    double g2 = 0, r2b = 0;
    CHECK(log_trend(bumpy, 5, &g2, &r2b));
    CHECK(r2b < 0.5);
    CHECK(r2b < r2);
}

/* Empresa de laboratorio con cifras redondas para poder verificar a mano. */
static FinPeriod mk_period(void)
{
    FinPeriod p;
    memset(&p, 0, sizeof p);
    double *f = (double *)&p;
    for (size_t i = 0; i < sizeof p / sizeof(double); i++) f[i] = NA_D;
    p.period_end = date_from_ymd(2024, 12, 31);
    p.ptype = 'A';

    p.revenue        = 1000.0;
    p.cogs           =  600.0;
    p.gross_profit   =  400.0;
    p.sga            =  150.0;
    p.ebit           =  200.0;
    p.interest_expense = 20.0;
    p.pretax_income  =  180.0;
    p.tax_expense    =   45.0;    /* tipo efectivo 25% */
    p.net_income     =  135.0;
    p.shares_diluted =  100.0;
    p.eps_diluted    =    1.35;

    p.assets              = 2000.0;
    p.current_assets      =  800.0;
    p.current_liabilities =  400.0;
    p.cash                =  300.0;
    p.short_term_inv      =  100.0;
    p.inventory           =  200.0;
    p.receivables         =  150.0;
    p.ppe_net             =  700.0;
    p.goodwill            =  200.0;
    p.liabilities         = 1100.0;
    p.debt_current        =  100.0;
    p.debt_noncurrent     =  500.0;
    p.equity              =  900.0;
    p.retained_earnings   =  400.0;

    p.cfo        = 250.0;
    p.capex      =  80.0;
    p.dep_amort  =  50.0;
    p.sbc        =  30.0;
    p.dividends_paid = 40.0;
    p.buybacks       = 20.0;
    return p;
}

static void test_fin_metrics(void)
{
    FinPeriod p = mk_period();
    FinMetrics m;

    TCASE("metricas: margenes");
    fin_metrics(&p, NULL, &m);
    CHECK_NEAR(m.gross_margin, 0.40, 1e-12);       /* 400/1000 */
    CHECK_NEAR(m.oper_margin, 0.20, 1e-12);        /* 200/1000 */
    CHECK_NEAR(m.net_margin, 0.135, 1e-12);        /* 135/1000 */
    CHECK_NEAR(m.fcf, 170.0, 1e-12);               /* CFO 250 - capex 80 */
    CHECK_NEAR(m.fcf_margin, 0.17, 1e-12);
    CHECK_NEAR(m.fcf_ex_sbc, 140.0, 1e-12);        /* 170 - SBC 30 */
    CHECK_NEAR(m.ebitda, 250.0, 1e-12);            /* EBIT 200 + D&A 50 */
    CHECK_NEAR(m.ebitda_margin, 0.25, 1e-12);

    TCASE("metricas: rentabilidad sobre saldos de cierre");
    CHECK_NEAR(m.roe, 135.0 / 900.0, 1e-12);       /* 15% */
    CHECK_NEAR(m.roa, 135.0 / 2000.0, 1e-12);      /* 6.75% */
    CHECK_NEAR(m.gross_profitability, 0.20, 1e-12);/* 400/2000 */
    CHECK_NEAR(m.tax_rate, 0.25, 1e-12);           /* 45/180 */
    CHECK_NEAR(m.nopat, 150.0, 1e-12);             /* 200 * (1-0.25) */

    /* Capital invertido = equity 900 + deuda 600 - liquidez 400 = 1100
     * ROIC = NOPAT 150 / 1100 = 13.6364% */
    CHECK_NEAR(m.invested_capital, 1100.0, 1e-12);
    CHECK_NEAR(m.roic, 150.0 / 1100.0, 1e-12);
    /* Sin goodwill: 1100 - 200 = 900 -> 16.6667% */
    CHECK_NEAR(m.roic_ex_goodwill, 150.0 / 900.0, 1e-12);
    CHECK(m.roic_ex_goodwill > m.roic);

    TCASE("metricas: solvencia y calidad del beneficio");
    CHECK_NEAR(m.total_debt, 600.0, 1e-12);
    CHECK_NEAR(m.net_debt, 200.0, 1e-12);          /* 600 - (300+100) */
    CHECK_NEAR(m.net_debt_ebitda, 0.8, 1e-12);     /* 200/250 */
    CHECK_NEAR(m.interest_coverage, 10.0, 1e-12);  /* 200/20 */
    CHECK_NEAR(m.current_ratio, 2.0, 1e-12);       /* 800/400 */
    CHECK_NEAR(m.equity_ratio, 0.45, 1e-12);       /* 900/2000 */
    CHECK_NEAR(m.cash_conversion, 1.0, 1e-12);     /* CFO 250 / EBITDA 250 */
    /* Accruals = (BN 135 - CFO 250) / activo 2000 = -0.0575 (negativo = bueno) */
    CHECK_NEAR(m.accruals, -0.0575, 1e-12);
    CHECK_NEAR(m.shareholder_payout, 60.0, 1e-12); /* 40 + 20 */

    TCASE("metricas: con periodo anterior se usan saldos MEDIOS");
    FinPeriod prev = mk_period();
    prev.equity = 700.0;
    prev.assets = 1800.0;
    prev.shares_diluted = 98.0;
    fin_metrics(&p, &prev, &m);
    CHECK(m.used_avg);
    CHECK_NEAR(m.roe, 135.0 / 800.0, 1e-12);       /* media (900+700)/2 */
    CHECK_NEAR(m.roa, 135.0 / 1900.0, 1e-12);
    /* Dilucion: 100/98 - 1 = 2.0408% */
    CHECK_NEAR(m.dilution_1y, 100.0 / 98.0 - 1.0, 1e-12);

    TCASE("metricas: los datos que faltan dan NaN, nunca cero");
    FinPeriod empty;
    memset(&empty, 0, sizeof empty);
    double *fe = (double *)&empty;
    for (size_t i = 0; i < sizeof empty / sizeof(double); i++) fe[i] = NA_D;
    fin_metrics(&empty, NULL, &m);
    CHECK(IS_NA(m.gross_margin));
    CHECK(IS_NA(m.roic));
    CHECK(IS_NA(m.fcf));
    CHECK(IS_NA(m.net_debt));
    CHECK(IS_NA(m.interest_coverage));

    TCASE("metricas: capital invertido negativo no produce un ROIC absurdo");
    FinPeriod neg = mk_period();
    neg.equity = 50.0;
    neg.cash = 5000.0;                              /* caja enorme */
    fin_metrics(&neg, NULL, &m);
    CHECK(IS_NA(m.roic));                           /* y no un -3% que parezca real */

    TCASE("metricas: beneficio bruto se deriva si no lo publican");
    FinPeriod nogp = mk_period();
    nogp.gross_profit = NA_D;
    fin_metrics(&nogp, NULL, &m);
    CHECK_NEAR(m.gross_margin, 0.40, 1e-12);        /* (1000-600)/1000 */

    TCASE("metricas: un tipo impositivo absurdo no contamina el NOPAT");
    FinPeriod wt = mk_period();
    wt.tax_expense = -500.0;                        /* credito fiscal extraordinario */
    fin_metrics(&wt, NULL, &m);
    CHECK_NEAR(m.tax_rate, 0.21, 1e-12);            /* cae al tipo por defecto */
}

static void test_piotroski(void)
{
    FinPeriod cur = mk_period(), prev = mk_period();

    TCASE("Piotroski: empresa que mejora en todo puntua 9");
    prev.net_income = 100.0;   prev.assets = 2200.0;        /* ROA y rotacion suben */
    prev.debt_noncurrent = 600.0;                            /* deuda baja */
    prev.current_assets = 700.0; prev.current_liabilities = 400.0;  /* liquidez sube */
    prev.shares_diluted = 100.0;                             /* sin dilucion */
    prev.gross_profit = 350.0; prev.revenue = 1000.0;        /* margen sube */
    prev.cogs = 650.0;
    Piotroski pz;
    score_piotroski(&cur, &prev, &pz);
    CHECK_EQ_I(pz.available, 9);
    CHECK_EQ_I(pz.score, 9);
    CHECK(pz.roa_pos && pz.cfo_pos && pz.roa_up && pz.quality_accruals);
    CHECK(pz.leverage_down && pz.current_up && pz.no_dilution);
    CHECK(pz.margin_up);

    TCASE("Piotroski: empresa que empeora en todo puntua bajo");
    FinPeriod bad = mk_period();
    bad.net_income = -50.0;      /* ROA negativo */
    bad.cfo = -20.0;             /* CFO negativo */
    bad.debt_noncurrent = 800.0; /* mas deuda */
    bad.shares_diluted = 120.0;  /* dilucion */
    bad.gross_profit = 200.0;
    bad.revenue = 900.0;
    score_piotroski(&bad, &prev, &pz);
    CHECK(pz.score <= 2);
    CHECK(!pz.roa_pos);
    CHECK(!pz.cfo_pos);
    CHECK(!pz.no_dilution);

    TCASE("Piotroski: sin ejercicio anterior no hay score");
    score_piotroski(&cur, NULL, &pz);
    CHECK_EQ_I(pz.score, -1);

    TCASE("Piotroski: con muy pocos criterios evaluables se abstiene");
    FinPeriod thin;
    memset(&thin, 0, sizeof thin);
    double *f = (double *)&thin;
    for (size_t i = 0; i < sizeof thin / sizeof(double); i++) f[i] = NA_D;
    score_piotroski(&thin, &thin, &pz);
    CHECK_EQ_I(pz.score, -1);        /* mejor "no lo se" que un 0 enganoso */
}

static void test_altman(void)
{
    FinPeriod p = mk_period();
    Altman z;

    TCASE("Altman: valores conocidos");
    /* market cap 3000, pasivo 1100
     * X1 = (800-400)/2000 = 0.20
     * X2 = 400/2000       = 0.20
     * X3 = 200/2000       = 0.10
     * X4 = 3000/1100      = 2.727273
     * X5 = 1000/2000      = 0.50
     * Z = 1.2(0.2)+1.4(0.2)+3.3(0.1)+0.6(2.727273)+1.0(0.5)
     *   = 0.24+0.28+0.33+1.636364+0.5 = 2.986364  -> zona gris (justo) */
    score_altman(&p, 3000.0, &z);
    CHECK_NEAR(z.x1, 0.20, 1e-12);
    CHECK_NEAR(z.x2, 0.20, 1e-12);
    CHECK_NEAR(z.x3, 0.10, 1e-12);
    CHECK_NEAR(z.x4, 3000.0 / 1100.0, 1e-12);
    CHECK_NEAR(z.x5, 0.50, 1e-12);
    CHECK_NEAR(z.z, 2.986364, 1e-6);
    CHECK_EQ_S(z.zone, "gris");

    TCASE("Altman: las zonas se separan donde toca");
    score_altman(&p, 3100.0, &z);          /* sube X4 -> pasa de 2.99 */
    CHECK_EQ_S(z.zone, "segura");
    FinPeriod weak = mk_period();
    weak.retained_earnings = -500.0;
    weak.ebit = 10.0;
    weak.current_assets = 300.0;
    score_altman(&weak, 300.0, &z);
    CHECK_EQ_S(z.zone, "riesgo");

    TCASE("Altman: sin datos, n/d y no un cero");
    FinPeriod empty;
    memset(&empty, 0, sizeof empty);
    double *f = (double *)&empty;
    for (size_t i = 0; i < sizeof empty / sizeof(double); i++) f[i] = NA_D;
    score_altman(&empty, 1000.0, &z);
    CHECK(IS_NA(z.z));
    CHECK_EQ_S(z.zone, "n/d");
}

static void test_beneish(void)
{
    TCASE("Beneish: empresa estable no dispara la bandera");
    FinPeriod cur = mk_period(), prev = mk_period();
    Beneish b;
    score_beneish(&cur, &prev, &b);
    CHECK(b.available >= 6);
    CHECK(!IS_NA(b.m));
    /* Con todo idéntico, los índices valen 1 y TATA es negativo (CFO > BN),
     * así que el M-Score debe quedar cómodamente por debajo del umbral. */
    CHECK(!b.flag);
    CHECK_NEAR(b.sgi, 1.0, 1e-12);
    CHECK_NEAR(b.gmi, 1.0, 1e-12);
    CHECK_NEAR(b.lvgi, 1.0, 1e-12);

    TCASE("Beneish: clientes disparados y beneficio sin caja si la disparan");
    FinPeriod bad = mk_period();
    bad.receivables = 600.0;      /* clientes x4 con ventas planas */
    bad.net_income = 400.0;
    bad.cfo = 50.0;               /* beneficio muy por encima de la caja */
    score_beneish(&bad, &prev, &b);
    CHECK(b.dsri > 3.0);
    CHECK(b.tata > 0.15);
    CHECK(b.m > -1.78);
    CHECK(b.flag);

    TCASE("Beneish: sin periodo anterior no hay score");
    score_beneish(&cur, NULL, &b);
    CHECK(IS_NA(b.m));
}

static void test_valuation(void)
{
    FinPeriod p = mk_period();
    FinMetrics m;
    fin_metrics(&p, NULL, &m);
    Valuation v;

    TCASE("valoracion: capitalizacion, EV y multiplos");
    /* precio 30, 100 acciones diluidas -> cap 3000
     * EV = 3000 + deuda 600 - liquidez 400 = 3200 */
    val_compute(&p, &m, 30.0, &v);
    CHECK_NEAR(v.market_cap, 3000.0, 1e-9);
    CHECK_NEAR(v.enterprise_value, 3200.0, 1e-9);
    CHECK_NEAR(v.pe, 3000.0 / 135.0, 1e-9);        /* 22.22x */
    CHECK_NEAR(v.pe_diluted, 30.0 / 1.35, 1e-9);
    CHECK_NEAR(v.ev_ebit, 3200.0 / 200.0, 1e-9);   /* 16.0x */
    CHECK_NEAR(v.ev_ebitda, 3200.0 / 250.0, 1e-9); /* 12.8x */
    CHECK_NEAR(v.ev_sales, 3.2, 1e-9);
    CHECK_NEAR(v.ev_fcf, 3200.0 / 170.0, 1e-9);
    CHECK_NEAR(v.pb, 3000.0 / 900.0, 1e-9);
    CHECK_NEAR(v.fcf_yield, 170.0 / 3000.0, 1e-9); /* 5.67% */
    CHECK_NEAR(v.earnings_yield, 200.0 / 3200.0, 1e-9);
    CHECK_NEAR(v.dividend_yield, 40.0 / 3000.0, 1e-9);
    CHECK_NEAR(v.shareholder_yield, 60.0 / 3000.0, 1e-9);

    TCASE("valoracion: con perdidas el PER es n/d, no un negativo enganoso");
    FinPeriod loss = mk_period();
    loss.net_income = -50.0;
    loss.ebit = -30.0;
    loss.eps_diluted = -0.5;
    FinMetrics ml;
    fin_metrics(&loss, NULL, &ml);
    val_compute(&loss, &ml, 30.0, &v);
    CHECK(IS_NA(v.pe));                  /* un PER de -60 no significa "barato" */
    CHECK(IS_NA(v.pe_diluted));
    CHECK(IS_NA(v.ev_ebit));
    CHECK(!IS_NA(v.market_cap));         /* la capitalizacion si existe */
    CHECK(!IS_NA(v.fcf_yield));          /* los yields si admiten signo */

    TCASE("valoracion: sin precio o sin acciones no se inventa nada");
    val_compute(&p, &m, NA_D, &v);
    CHECK(IS_NA(v.market_cap));
    FinPeriod nosh = mk_period();
    nosh.shares_diluted = NA_D;
    nosh.shares_outstanding = NA_D;
    val_compute(&nosh, &m, 30.0, &v);
    CHECK(IS_NA(v.market_cap));
}

static void test_dcf(void)
{
    TCASE("DCF: caso calculable a mano");
    /* FCF 100, crecimiento 0%, WACC 10%, terminal 0%, 1 anio:
     * PV flujo = 100/1.1 = 90.909091
     * terminal = 100/0.10 = 1000 -> PV = 1000/1.1 = 909.090909
     * total = 1000.0 exacto */
    CHECK_NEAR(val_dcf(100, 0.0, 0.10, 0.0, 1, 0.0), 1000.0, 1e-9);

    TCASE("DCF: la deuda neta se resta del equity");
    CHECK_NEAR(val_dcf(100, 0.0, 0.10, 0.0, 1, 200.0), 800.0, 1e-9);

    TCASE("DCF: mas crecimiento vale mas; mas WACC vale menos");
    double v0 = val_dcf(100, 0.00, 0.10, 0.02, 10, 0);
    double v1 = val_dcf(100, 0.05, 0.10, 0.02, 10, 0);
    double v2 = val_dcf(100, 0.00, 0.14, 0.02, 10, 0);
    CHECK(v1 > v0);
    CHECK(v2 < v0);

    TCASE("DCF: WACC <= crecimiento terminal no se calcula");
    CHECK(IS_NA(val_dcf(100, 0.03, 0.02, 0.02, 10, 0)));
    CHECK(IS_NA(val_dcf(100, 0.03, 0.02, 0.05, 10, 0)));
    CHECK(IS_NA(val_dcf(NA_D, 0.03, 0.10, 0.02, 10, 0)));

    TCASE("reverse DCF: recupera el crecimiento que se uso para valorar");
    /* Valoramos con un 7% y luego preguntamos que crecimiento descuenta ese
     * precio: tiene que devolver el 7%. Es el test que prueba la biseccion. */
    double target = val_dcf(100, 0.07, 0.09, 0.025, 10, 0.0);
    ReverseDcf r;
    val_reverse_dcf(target, 100, 0.09, 0.025, 10, &r);
    CHECK(r.converged);
    CHECK_NEAR(r.implied_growth, 0.07, 1e-6);

    TCASE("reverse DCF: otro punto de control");
    target = val_dcf(250, -0.02, 0.08, 0.02, 10, 0.0);
    val_reverse_dcf(target, 250, 0.08, 0.02, 10, &r);
    CHECK(r.converged);
    CHECK_NEAR(r.implied_growth, -0.02, 1e-6);

    TCASE("reverse DCF: con FCF negativo se abstiene");
    val_reverse_dcf(1000, -50, 0.09, 0.025, 10, &r);
    CHECK(!r.converged);
    CHECK(IS_NA(r.implied_growth));

    TCASE("reverse DCF: precio fuera del rango de busqueda se declara, no se trunca");
    val_reverse_dcf(1e12, 100, 0.09, 0.025, 10, &r);   /* precio absurdo */
    CHECK(!r.converged);
    CHECK(IS_NA(r.implied_growth));
}

/* Escribe un hecho en la base de pruebas. */
static void put(FactWriter *w, const char *concept, const char *start,
                const char *end, const char *filed, char pt, double val)
{
    Fact f;
    memset(&f, 0, sizeof f);
    f.period_start = DATE_INVALID;
    if (start) date_parse(start, &f.period_start);
    date_parse(end, &f.period_end);
    date_parse(filed, &f.filed);
    f.val = val;
    f.ptype = pt;
    snprintf(f.unit, sizeof f.unit, "USD");
    snprintf(f.tag, sizeof f.tag, "T");
    CHECK(fact_writer_add(w, concept, &f) == OK);
}

/* Reproduce el patrón real de Apple, que destapó dos bugs:
 *   - el estado de flujos sólo se publica ACUMULADO en los 10-Q
 *   - el Q4 no existe como periodo suelto
 * Ejercicio natural 2024, cierres 03-31, 06-30, 09-30, 12-31. */
static void test_fin_load_derivations(void)
{
    const char *path = "data/test_fin.db";
    remove(path);
    Db db;
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);
    int64_t id = 0;
    CHECK(db_instrument_upsert(&db, "DRV", NULL, NULL, "USD", "US", &id) == OK);

    CHECK(db_begin(&db) == OK);
    FactWriter w;
    CHECK(fact_writer_open(&w, &db, id) == OK);

    /* Ventas: trimestrales sueltas (Q1..Q3) y el ejercicio completo. */
    put(&w, "revenue", "2024-01-01", "2024-03-31", "2024-04-30", PT_QUARTER, 100);
    put(&w, "revenue", "2024-01-01", "2024-06-30", "2024-07-30", PT_YTD,     210);
    put(&w, "revenue", "2024-01-01", "2024-09-30", "2024-10-30", PT_YTD,     330);
    put(&w, "revenue", "2024-01-01", "2024-12-31", "2025-02-15", PT_ANNUAL,  460);

    /* Flujo de caja: SÓLO acumulado, nunca trimestral. */
    put(&w, "cfo", "2024-01-01", "2024-03-31", "2024-04-30", PT_QUARTER, 20);
    put(&w, "cfo", "2024-01-01", "2024-06-30", "2024-07-30", PT_YTD,     45);
    put(&w, "cfo", "2024-01-01", "2024-09-30", "2024-10-30", PT_YTD,     75);
    put(&w, "cfo", "2024-01-01", "2024-12-31", "2025-02-15", PT_ANNUAL, 110);

    /* Acciones medias: NO son un flujo, aunque XBRL las marque como duración. */
    put(&w, "shares_diluted", "2024-01-01", "2024-03-31", "2024-04-30", PT_QUARTER, 1000);
    put(&w, "shares_diluted", "2024-01-01", "2024-06-30", "2024-07-30", PT_YTD,     1000);
    put(&w, "shares_diluted", "2024-01-01", "2024-09-30", "2024-10-30", PT_YTD,     1000);
    put(&w, "shares_diluted", "2024-01-01", "2024-12-31", "2025-02-15", PT_ANNUAL,  1000);

    /* Un saldo de balance, para comprobar que no se resta. */
    put(&w, "assets", NULL, "2024-12-31", "2025-02-15", PT_INSTANT, 5000);
    fact_writer_close(&w);
    CHECK(db_commit(&db) == OK);

    Arena a;
    CHECK(arena_init(&a, 8u << 20, "test") == OK);
    Fin f;
    CHECK(fin_load(&a, &db, id, 0, &f) == OK);

    TCASE("fin_load: los trimestres escondidos en los acumulados se recuperan");
    CHECK_EQ_I(f.n_ann, 1);
    CHECK_EQ_I(f.n_qtr, 4);              /* Q1 directo + Q2,Q3 de YTD + Q4 del anual */
    CHECK(f.ytd_derived > 0);
    CHECK_EQ_I(f.q4_derived, 1);

    /* Q2 = YTD(6m) 210 - Q1 100 = 110;  Q3 = 330 - 210 = 120 */
    CHECK_NEAR(f.qtr[0].revenue, 100.0, 1e-9);
    CHECK_NEAR(f.qtr[1].revenue, 110.0, 1e-9);
    CHECK_NEAR(f.qtr[2].revenue, 120.0, 1e-9);
    /* Q4 = anual 460 - (100+110+120) = 130 */
    CHECK_NEAR(f.qtr[3].revenue, 130.0, 1e-9);

    TCASE("fin_load: el flujo de caja, que solo venia acumulado, queda completo");
    CHECK_NEAR(f.qtr[0].cfo, 20.0, 1e-9);
    CHECK_NEAR(f.qtr[1].cfo, 25.0, 1e-9);   /* 45 - 20 */
    CHECK_NEAR(f.qtr[2].cfo, 30.0, 1e-9);   /* 75 - 45 */
    CHECK_NEAR(f.qtr[3].cfo, 35.0, 1e-9);   /* 110 - 75 */

    TCASE("fin_load: las acciones medias se promedian, NUNCA se restan");
    /* El bug original: Q4 = 1000 - 3x1000 = -2000, y la dilucion salia -77%. */
    for (size_t i = 0; i < f.n_qtr; i++) {
        CHECK(f.qtr[i].shares_diluted > 0);
        CHECK_NEAR(f.qtr[i].shares_diluted, 1000.0, 1e-9);
    }

    TCASE("fin_load: el TTM suma los flujos y no las acciones");
    CHECK(f.has_ttm);
    CHECK_NEAR(f.ttm.revenue, 460.0, 1e-9);   /* = el ejercicio completo */
    CHECK_NEAR(f.ttm.cfo, 110.0, 1e-9);
    CHECK_NEAR(f.ttm.shares_diluted, 1000.0, 1e-9);   /* media, no 4000 */

    TCASE("fin_load: los saldos no se suman ni se restan");
    CHECK_NEAR(f.ttm.assets, 5000.0, 1e-9);
    CHECK_NEAR(f.ann[0].assets, 5000.0, 1e-9);

    TCASE("fin_load: respeta el point-in-time");
    Fin f2;
    CHECK(fin_load(&a, &db, id, date_from_ymd(2024, 8, 1), &f2) == OK);
    CHECK_EQ_I(f2.n_ann, 0);             /* el 10-K aun no se habia publicado */
    CHECK_EQ_I(f2.q4_derived, 0);        /* sin ejercicio, no hay Q4 que derivar */
    CHECK_EQ_I(f2.n_qtr, 2);             /* solo Q1 y el Q2 sacado del acumulado */

    arena_free(&a);
    db_close(&db);
    remove(path);
    remove("data/test_fin.db-wal");
    remove("data/test_fin.db-shm");
}

int main(void)
{
    puts("test_analytics");
    test_fin_load_derivations();
    test_stats();
    test_fin_metrics();
    test_piotroski();
    test_altman();
    test_beneish();
    test_valuation();
    test_dcf();
    return TEST_REPORT();
}
