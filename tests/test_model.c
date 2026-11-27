/* Tests de la fase 2: sectores, riesgo y score multifactor cross-sectional.
 * Valores de referencia calculados a mano donde es posible. */
#include "test_util.h"

#include "../src/analytics/risk.h"
#include "../src/analytics/stats.h"
#include "../src/data/sectors.h"
#include "../src/model/factor.h"

#include <stdlib.h>

#define NA_D (0.0 / 0.0)

static void test_sectors(void)
{
    TCASE("sectores: SIC -> sector");
    CHECK_EQ_I(sector_from_sic(3571), SEC_TECH);          /* ordenadores (AAPL) */
    CHECK_EQ_I(sector_from_sic(7372), SEC_TECH);          /* software (MSFT) */
    CHECK_EQ_I(sector_from_sic(3674), SEC_TECH);          /* semiconductores */
    CHECK_EQ_I(sector_from_sic(2834), SEC_HEALTHCARE);    /* farmacia */
    CHECK_EQ_I(sector_from_sic(2080), SEC_CONS_STAPLES);  /* bebidas (KO) */
    CHECK_EQ_I(sector_from_sic(1311), SEC_ENERGY);        /* petroleo y gas */
    CHECK_EQ_I(sector_from_sic(2911), SEC_ENERGY);        /* refino (CVX) */
    CHECK_EQ_I(sector_from_sic(4011), SEC_INDUSTRIALS);   /* ferrocarril (UNP) */
    CHECK_EQ_I(sector_from_sic(4813), SEC_COMMS);         /* telecos */
    CHECK_EQ_I(sector_from_sic(4911), SEC_UTILITIES);
    CHECK_EQ_I(sector_from_sic(6021), SEC_FINANCIALS);    /* banca */
    CHECK_EQ_I(sector_from_sic(6798), SEC_REIT);
    CHECK_EQ_I(sector_from_sic(5912), SEC_CONS_DISC);
    CHECK_EQ_I(sector_from_sic(0), SEC_UNKNOWN);
    CHECK_EQ_I(sector_from_sic(-5), SEC_UNKNOWN);

    TCASE("sectores: los rangos especificos ganan a los genericos");
    /* 2834 cae dentro de 2800-2833 quimica y de su propio rango de farmacia. */
    CHECK_EQ_I(sector_from_sic(2821), SEC_MATERIALS);
    CHECK_EQ_I(sector_from_sic(2834), SEC_HEALTHCARE);
    /* 6798 cae dentro de 6600-6999 financiero. */
    CHECK_EQ_I(sector_from_sic(6799), SEC_FINANCIALS);
    CHECK_EQ_I(sector_from_sic(6798), SEC_REIT);

    TCASE("sectores: ida y vuelta por nombre");
    for (int s = 0; s < SEC__COUNT; s++)
        CHECK_EQ_I(sector_from_name(sector_name((Sector)s)), s);
    CHECK_EQ_I(sector_from_name("no existe"), SEC_UNKNOWN);
    CHECK_EQ_I(sector_from_name(NULL), SEC_UNKNOWN);

    TCASE("sectores: bancos y REIT necesitan modelo propio");
    CHECK(sector_needs_own_model(SEC_FINANCIALS));
    CHECK(sector_needs_own_model(SEC_REIT));
    CHECK(!sector_needs_own_model(SEC_TECH));
    CHECK(!sector_needs_own_model(SEC_UTILITIES));
}

/* Serie sintetica de precios a partir de rentabilidades diarias dadas. */
static void mk_series(Arena *a, RetSeries *s, const double *rets, size_t n,
                      double p0, Date start)
{
    s->d  = ARENA_ARR(a, Date, n + 1);
    s->px = ARENA_ARR(a, double, n + 1);
    s->r  = ARENA_ARR(a, double, n + 1);
    s->n  = n + 1;
    s->d[0] = start;
    s->px[0] = p0;
    s->r[0] = NA_D;
    for (size_t i = 0; i < n; i++) {
        s->d[i + 1]  = start + (Date)i + 1;
        s->px[i + 1] = s->px[i] * (1.0 + rets[i]);
        s->r[i + 1]  = rets[i];
    }
}

static void test_risk_basics(void)
{
    Arena a;
    CHECK(arena_init(&a, 8u << 20, "test") == OK);
    Date t0 = date_from_ymd(2020, 1, 1);

    TCASE("riesgo: volatilidad anualizada");
    /* Serie que alterna +1% y -1%: desviacion tipica diaria = 0.01 (media 0),
     * muestral sobre 252 obs ~ 0.010; anualizada = 0.01*sqrt(252) = 15.87% */
    double alt[252];
    for (int i = 0; i < 252; i++) alt[i] = (i % 2) ? -0.01 : 0.01;
    RetSeries s;
    mk_series(&a, &s, alt, 252, 100.0, t0);
    double vol = risk_volatility(&s, 0);
    CHECK_NEAR(vol, 0.01 * sqrt(252.0), 0.005);

    TCASE("riesgo: una serie plana tiene volatilidad cero");
    double flat[100];
    for (int i = 0; i < 100; i++) flat[i] = 0.0;
    RetSeries sf;
    mk_series(&a, &sf, flat, 100, 100.0, t0);
    CHECK_NEAR(risk_volatility(&sf, 0), 0.0, 1e-12);

    TCASE("riesgo: beta contra si misma es 1, correlacion tambien");
    CHECK_NEAR(risk_beta(&s, &s, false), 1.0, 1e-9);
    CHECK_NEAR(risk_correlation(&s, &s), 1.0, 1e-9);

    TCASE("riesgo: ajuste de Blume acerca la beta a 1");
    /* Serie con el doble de amplitud: beta 2 -> ajustada 0.67*2+0.33 = 1.67 */
    double dbl[252];
    for (int i = 0; i < 252; i++) dbl[i] = alt[i] * 2.0;
    RetSeries s2;
    mk_series(&a, &s2, dbl, 252, 100.0, t0);
    CHECK_NEAR(risk_beta(&s2, &s, false), 2.0, 0.01);
    CHECK_NEAR(risk_beta(&s2, &s, true), 0.67 * 2.0 + 0.33, 0.01);

    TCASE("riesgo: correlacion inversa");
    double inv[252];
    for (int i = 0; i < 252; i++) inv[i] = -alt[i];
    RetSeries si;
    mk_series(&a, &si, inv, 252, 100.0, t0);
    CHECK_NEAR(risk_correlation(&s, &si), -1.0, 1e-9);

    TCASE("riesgo: muestra corta no produce beta inventada");
    double few[5] = { 0.01, -0.01, 0.02, -0.02, 0.0 };
    RetSeries sfew;
    mk_series(&a, &sfew, few, 5, 100.0, t0);
    CHECK(IS_NA(risk_beta(&sfew, &s, false)));

    arena_free(&a);
}

static void test_drawdown_and_momentum(void)
{
    Arena a;
    CHECK(arena_init(&a, 8u << 20, "test") == OK);
    Date t0 = date_from_ymd(2020, 1, 1);

    TCASE("drawdown: caida y recuperacion conocidas");
    /* 100 -> 120 -> 60 -> 130. MaxDD = 60/120-1 = -50% */
    double r[3];
    r[0] = 0.20;                       /* 100 -> 120 */
    r[1] = -0.50;                      /* 120 -> 60  */
    r[2] = 130.0 / 60.0 - 1.0;         /* 60  -> 130 */
    RetSeries s;
    mk_series(&a, &s, r, 3, 100.0, t0);

    Drawdown dd;
    risk_max_drawdown(&s, &dd);
    CHECK_NEAR(dd.max_dd, -0.50, 1e-9);
    CHECK_EQ_I(dd.peak, t0 + 1);       /* el maximo estaba en 120 */
    CHECK_EQ_I(dd.trough, t0 + 2);
    CHECK_EQ_I(dd.duration_days, 1);
    CHECK(dd.recovered);
    CHECK_EQ_I(dd.recovery_days, 1);

    TCASE("drawdown: serie siempre al alza no tiene caida");
    double up[10];
    for (int i = 0; i < 10; i++) up[i] = 0.01;
    RetSeries su;
    mk_series(&a, &su, up, 10, 100.0, t0);
    risk_max_drawdown(&su, &dd);
    CHECK_NEAR(dd.max_dd, 0.0, 1e-12);

    TCASE("momentum 12-1: se salta el ultimo mes a proposito");
    /* 300 sesiones: +0.1% diario hasta la 279 y luego un desplome. El 12-1
     * debe IGNORAR el desplome del ultimo mes; el retorno simple no. */
    double m[300];
    for (int i = 0; i < 300; i++) m[i] = (i < 279) ? 0.001 : -0.02;
    RetSeries sm;
    mk_series(&a, &sm, m, 300, 100.0, t0);

    double mom = risk_momentum_12_1(&sm);
    double full = risk_return_window(&sm, 252, 0);
    CHECK(!IS_NA(mom));
    CHECK(mom > 0);            /* los 12 meses previos al ultimo mes subieron */
    CHECK(full < mom);         /* incluir el ultimo mes destroza la cifra */

    TCASE("52 semanas: distancia al maximo");
    double h = risk_from_52w_high(&sm);
    CHECK(h < 0);              /* viene de desplomarse: por debajo del maximo */
    RetSeries su2;
    mk_series(&a, &su2, up, 10, 100.0, t0);
    CHECK_NEAR(risk_from_52w_high(&su2), 0.0, 1e-12);   /* en maximos */

    arena_free(&a);
}

static void test_var(void)
{
    Arena a;
    CHECK(arena_init(&a, 8u << 20, "test") == OK);
    Date t0 = date_from_ymd(2020, 1, 1);

    TCASE("VaR: percentil empirico y CVaR peor que el VaR");
    /* 100 dias: 95 de +0.1% y 5 de -5%. El percentil 5 cae en la cola. */
    double r[100];
    for (int i = 0; i < 100; i++) r[i] = (i < 95) ? 0.001 : -0.05;
    RetSeries s;
    mk_series(&a, &s, r, 100, 100.0, t0);

    ValueAtRisk v;
    CHECK(risk_var(&a, &s, 0.95, &v) == OK);
    CHECK(v.var_daily > 0);
    CHECK(v.cvar_daily >= v.var_daily);   /* el CVaR nunca es mejor que el VaR */
    CHECK_NEAR(v.var_annual, v.var_daily * sqrt(252.0), 1e-9);

    TCASE("VaR: muestra insuficiente se declara, no se estima");
    double few[10];
    for (int i = 0; i < 10; i++) few[i] = 0.01;
    RetSeries sf;
    mk_series(&a, &sf, few, 10, 100.0, t0);
    CHECK(risk_var(&a, &sf, 0.95, &v) != OK);

    arena_free(&a);
}

/* Candidato de laboratorio: todo NaN salvo lo que se fije en cada test. */
static Candidate mk_cand(const char *ticker, Sector s)
{
    Candidate c;
    memset(&c, 0, sizeof c);
    snprintf(c.ticker, sizeof c.ticker, "%s", ticker);
    c.sector = s;
    c.ev_ebit = c.ev_fcf = c.ev_sales = c.pb = NA_D;
    c.fcf_yield = c.earnings_yield = c.shareholder_yield = NA_D;
    c.roic = c.gross_profitability = c.fcf_margin = c.oper_margin = NA_D;
    c.accruals = c.net_debt_ebitda = c.interest_coverage = c.margin_stability = NA_D;
    c.mom_12_1 = c.mom_6_1 = c.from_52w_high = NA_D;
    c.volatility = c.beta = c.max_drawdown_3y = NA_D;
    c.revenue_cagr_5 = c.fcf_cagr_5 = c.growth_consistency = NA_D;
    c.m_score = c.altman_z = c.dilution_1y = NA_D;
    c.price = c.market_cap = c.enterprise_value = c.dollar_volume = NA_D;
    c.f_score = -1;
    return c;
}

static void test_factor_cross_sectional(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);
    FactorWeights w;
    factor_default_weights(&w);

    TCASE("factor: los pesos por defecto suman 1");
    CHECK_NEAR(w.value + w.quality + w.momentum + w.lowvol + w.growth, 1.0, 1e-12);

    TCASE("factor: el percentil es DENTRO del sector, no global");
    /* Dos sectores. En TECH los EV/EBIT son 10,20,30; en ENERGIA 1,2,3.
     * La barata de TECH (10) debe puntuar igual de bien en value que la
     * barata de ENERGIA (1), aunque en terminos absolutos sea 10 veces mas
     * cara. Sin normalizacion sectorial, TECH entera quedaria descartada. */
    /* El sub-score exige al menos la mitad de sus metricas, asi que hay que
     * rellenar varias, no solo EV/EBIT. */
    Candidate c[6];
    const char *names[6] = { "T1", "T2", "T3", "E1", "E2", "E3" };
    for (int i = 0; i < 6; i++) {
        Sector sec = (i < 3) ? SEC_TECH : SEC_ENERGY;
        double scale = (i < 3) ? 10.0 : 1.0;        /* TECH cotiza 10x mas caro */
        int k = i % 3;                              /* 0 = la barata del sector */
        c[i] = mk_cand(names[i], sec);
        c[i].ev_ebit  = scale * (1 + k);
        c[i].ev_fcf   = scale * (1 + k);
        c[i].ev_sales = scale * (1 + k);
        c[i].pb       = scale * (1 + k);
        c[i].fcf_yield        = 0.10 - 0.03 * k;
        c[i].earnings_yield   = 0.10 - 0.03 * k;
        c[i].shareholder_yield = 0.10 - 0.03 * k;
    }

    FactorScore fs[6];
    CHECK(factor_score_all(&a, c, 6, &w, fs) == OK);
    CHECK_NEAR(fs[0].value, fs[3].value, 1e-9);   /* la barata de cada sector */
    CHECK_NEAR(fs[2].value, fs[5].value, 1e-9);   /* la cara de cada sector */
    CHECK(fs[0].value > fs[2].value);             /* barata > cara */

    TCASE("factor: menos de 3 comparables no genera percentil");
    Candidate few[2];
    few[0] = mk_cand("A", SEC_TECH); few[0].ev_ebit = 10;
    few[1] = mk_cand("B", SEC_TECH); few[1].ev_ebit = 20;
    FactorScore ffs[2];
    CHECK(factor_score_all(&a, few, 2, &w, ffs) == OK);
    CHECK(IS_NA(ffs[0].value));
    CHECK(IS_NA(ffs[0].composite));

    arena_free(&a);
}

static void test_factor_vetoes(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);
    FactorWeights w;
    factor_default_weights(&w);

    /* Cinco empresas del mismo sector. La primera es barratisima pero con la
     * peor calidad de todas: la trampa de valor de manual. */
    Candidate c[5];
    for (int i = 0; i < 5; i++) {
        c[i] = mk_cand("X", SEC_INDUSTRIALS);
        snprintf(c[i].ticker, sizeof c[i].ticker, "X%d", i);
        c[i].ev_ebit    = 10.0 + i * 5.0;        /* X0 la mas barata */
        c[i].ev_fcf     = 10.0 + i * 5.0;
        c[i].ev_sales   = 10.0 + i * 5.0;
        c[i].pb         = 10.0 + i * 5.0;
        c[i].fcf_yield  = 0.09 - i * 0.01;
        c[i].earnings_yield = 0.09 - i * 0.01;
        c[i].shareholder_yield = 0.09 - i * 0.01;

        c[i].roic = 0.02 + i * 0.05;             /* X0 la peor calidad */
        c[i].gross_profitability = 0.05 + i * 0.05;
        c[i].fcf_margin = 0.01 + i * 0.03;
        c[i].oper_margin = 0.02 + i * 0.03;
        c[i].accruals = 0.10 - i * 0.03;
        c[i].net_debt_ebitda = 5.0 - i;
        c[i].interest_coverage = 1.0 + i * 3.0;
        c[i].margin_stability = -0.10 + i * 0.02;

        c[i].mom_12_1 = 0.05 * i;
        c[i].mom_6_1 = 0.03 * i;
        c[i].from_52w_high = -0.30 + i * 0.05;
        c[i].volatility = 0.50 - i * 0.05;
        c[i].beta = 1.5 - i * 0.1;
        c[i].max_drawdown_3y = -0.60 + i * 0.05;
        c[i].revenue_cagr_5 = 0.01 * i;
        c[i].fcf_cagr_5 = 0.01 * i;
        c[i].growth_consistency = 0.2 * i;
    }

    FactorScore fs[5];
    CHECK(factor_score_all(&a, c, 5, &w, fs) == OK);

    TCASE("factor: la mas barata con la peor calidad queda VETADA");
    CHECK(fs[0].value > fs[4].value);          /* si, es la mas barata */
    CHECK(fs[0].veto_quality);                 /* pero no entra */
    CHECK(!fs[0].eligible);
    CHECK(fs[4].eligible);

    TCASE("factor: el ranking es 1..n y ordena de mayor a menor score");
    int seen[6] = {0};
    for (int i = 0; i < 5; i++) {
        CHECK(fs[i].rank >= 1 && fs[i].rank <= 5);
        seen[fs[i].rank]++;
    }
    for (int r = 1; r <= 5; r++) CHECK_EQ_I(seen[r], 1);
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 5; j++)
            if (fs[i].rank < fs[j].rank) CHECK(fs[i].composite >= fs[j].composite);

    TCASE("factor: sin sub-score de calidad no hay elegibilidad");
    /* Una empresa a la que le faltan TODAS las metricas de calidad no puede
     * colarse puntuando solo en value: sin calidad, el veto no se puede
     * aplicar y entraria por la puerta de atras. */
    Candidate g[5];
    for (int i = 0; i < 5; i++) g[i] = c[i];
    g[4].roic = g[4].gross_profitability = g[4].fcf_margin = NA_D;
    g[4].oper_margin = g[4].accruals = g[4].net_debt_ebitda = NA_D;
    g[4].interest_coverage = g[4].margin_stability = NA_D;
    FactorScore gs[5];
    CHECK(factor_score_all(&a, g, 5, &w, gs) == OK);
    CHECK(IS_NA(gs[4].quality));
    CHECK(!gs[4].eligible);
    CHECK(!IS_NA(gs[4].composite));       /* sigue teniendo score, pero no entra */

    TCASE("factor: banderas de contabilidad y dilucion");
    Candidate h[5];
    for (int i = 0; i < 5; i++) h[i] = c[i];
    h[2].m_score = -1.0;        /* por encima del umbral -1.78 */
    h[3].dilution_1y = 0.08;    /* 8% de dilucion en un anio */
    FactorScore hs[5];
    CHECK(factor_score_all(&a, h, 5, &w, hs) == OK);
    CHECK(hs[2].flag_accounting);
    CHECK(!hs[0].flag_accounting);
    CHECK(hs[3].flag_dilution);
    CHECK(!hs[0].flag_dilution);

    arena_free(&a);
}

int main(void)
{
    puts("test_model");
    test_sectors();
    test_risk_basics();
    test_drawdown_and_momentum();
    test_var();
    test_factor_cross_sectional();
    test_factor_vetoes();
    return TEST_REPORT();
}
