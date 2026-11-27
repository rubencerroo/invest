/* Tests de la fase 4: costes, metricas de backtest y Deflated Sharpe.
 * El motor completo se prueba de extremo a extremo con datos reales; aqui van
 * las piezas que se pueden verificar contra numeros calculados a mano. */
#include "test_util.h"

#include "../src/analytics/stats.h"
#include "../src/backtest/costs.h"
#include "../src/backtest/metrics.h"

#include <stdlib.h>

#define NA_D (0.0 / 0.0)

static Date D(int y, int m, int d) { return date_from_ymd(y, m, d); }

static void test_costs(void)
{
    CostModel c;
    costs_default(&c);

    TCASE("costes: la comision tiene minimo");
    /* 100 EUR al 0,05% son 5 centimos, pero el minimo es 1 EUR. */
    c.spread_pct = 0; c.fx_spread = 0; c.slippage_pct = 0; c.itf_pct = 0;
    CHECK_EQ_I(costs_buy(&c, 10000), 100);
    /* 100.000 EUR al 0,05% son 50 EUR, muy por encima del minimo. */
    CHECK_EQ_I(costs_buy(&c, 10000000), 5000);

    TCASE("costes: el cambio de divisa pesa mas que la comision");
    costs_default(&c);
    Cents value = 1000000;                       /* 10.000 EUR */
    Cents total = costs_buy(&c, value);
    Cents fx_part = (Cents)(value * 0.0025);
    CHECK(fx_part > 500);                        /* 25 EUR de divisa */
    CHECK(total > fx_part);                      /* y ademas comision y spread */

    TCASE("costes: la venta no paga ITF (se paga al comprar)");
    costs_default(&c);
    c.itf_pct = 0.002;                           /* como una accion espanola */
    Cents b = costs_buy(&c, value);
    Cents s = costs_sell(&c, value);
    CHECK(b > s);
    CHECK_EQ_I(b - s, (Cents)(value * 0.002));

    TCASE("costes: el multiplicador de estres escala todo");
    costs_default(&c);
    Cents normal = costs_buy(&c, value);
    c.stress_multiplier = 1.5;
    CHECK_EQ_I(costs_buy(&c, value), (Cents)llround((double)normal * 1.5));

    TCASE("costes: importe nulo, coste nulo");
    CHECK_EQ_I(costs_buy(&c, 0), 0);
    CHECK_EQ_I(costs_sell(&c, -100), 0);
}

/* Curva sintetica con rentabilidad diaria constante. */
static void mk_curve(Arena *a, EquityCurve *eq, double daily, size_t n, Date t0)
{
    eq->d = ARENA_ARR(a, Date, n);
    eq->equity = ARENA_ARR(a, double, n);
    eq->n = n;
    eq->d[0] = t0;
    eq->equity[0] = 100000.0;
    for (size_t i = 1; i < n; i++) {
        eq->d[i] = t0 + (Date)i;
        eq->equity[i] = eq->equity[i - 1] * (1.0 + daily);
    }
}

static void test_perf_stats(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);

    TCASE("metricas: una curva que sube un 10% en un anio da CAGR 10%");
    /* 365 dias naturales con la rentabilidad diaria que compone al 10%. */
    EquityCurve eq;
    double daily = pow(1.10, 1.0 / 365.0) - 1.0;
    mk_curve(&a, &eq, daily, 366, D(2020, 1, 1));
    PerfStats ps;
    CHECK(bt_perf_stats(&a, &eq, 0.0, &ps) == OK);
    /* 366 puntos cubren 365 dias, y el anio son 365,25: la diferencia sale en
     * el cuarto decimal. Es la tolerancia correcta, no un error. */
    CHECK_NEAR(ps.cagr, 0.10, 1e-3);
    CHECK_NEAR(ps.final_multiple, 1.10, 1e-6);

    TCASE("metricas: sin caidas no hay drawdown");
    CHECK_NEAR(ps.max_dd, 0.0, 1e-12);
    CHECK_NEAR(ps.volatility, 0.0, 1e-9);    /* rentabilidad constante */

    TCASE("metricas: drawdown con valores conocidos");
    /* 100 -> 120 -> 60 -> 130: la maxima caida es 60/120-1 = -50% */
    EquityCurve e2;
    e2.d = ARENA_ARR(&a, Date, 4);
    e2.equity = ARENA_ARR(&a, double, 4);
    e2.n = 4;
    double vals[4] = { 100, 120, 60, 130 };
    for (int i = 0; i < 4; i++) { e2.d[i] = D(2020, 1, 1) + i * 90; e2.equity[i] = vals[i]; }
    CHECK(bt_perf_stats(&a, &e2, 0.0, &ps) == OK);
    CHECK_NEAR(ps.max_dd, -0.50, 1e-9);
    CHECK(ps.recovered);
    CHECK_NEAR(ps.final_multiple, 1.30, 1e-9);

    TCASE("metricas: rentabilidad por anio natural");
    YearReturn *yr = NULL;
    size_t ny = 0;
    EquityCurve e3;
    mk_curve(&a, &e3, daily, 800, D(2020, 1, 1));    /* cruza dos anios */
    CHECK(bt_yearly_returns(&a, &e3, &yr, &ny) == OK);
    CHECK(ny >= 2);
    CHECK_EQ_I(yr[0].year, 2020);
    CHECK_NEAR(yr[0].ret, 0.10, 0.01);               /* 2020 fue bisiesto */

    TCASE("metricas: una curva vacia no inventa numeros");
    EquityCurve e4 = { NULL, NULL, 0 };
    CHECK(bt_perf_stats(&a, &e4, 0.0, &ps) != OK);

    arena_free(&a);
}

static void test_relative(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);
    Date t0 = D(2020, 1, 1);

    TCASE("relativo: contra si misma, exceso cero y beta uno");
    /* La serie tiene que VARIAR: con rentabilidad constante la varianza del
     * "indice" es cero y la beta no esta definida, que es lo correcto pero no
     * lo que se quiere probar aqui. */
    EquityCurve s;
    s.d = ARENA_ARR(&a, Date, 500);
    s.equity = ARENA_ARR(&a, double, 500);
    s.n = 500;
    s.d[0] = t0; s.equity[0] = 100000.0;
    unsigned seed = 7;
    for (size_t i = 1; i < 500; i++) {
        seed = seed * 1103515245u + 12345u;
        double u = (double)((seed >> 16) & 0x7fff) / 32767.0 - 0.5;
        s.d[i] = t0 + (Date)i;
        s.equity[i] = s.equity[i - 1] * (1.0 + 0.0003 + u * 0.02);
    }
    RelativeStats rs;
    CHECK(bt_relative_stats(&a, &s, &s, &rs) == OK);
    CHECK_NEAR(rs.excess_cagr, 0.0, 1e-9);
    CHECK_NEAR(rs.tracking_error, 0.0, 1e-9);
    CHECK_NEAR(rs.beta, 1.0, 1e-9);

    TCASE("relativo: una estrategia peor tiene exceso negativo");
    EquityCurve b;
    mk_curve(&a, &b, 0.0005, 500, t0);      /* el indice sube mas */
    CHECK(bt_relative_stats(&a, &s, &b, &rs) == OK);
    CHECK(rs.excess_cagr < 0);

    TCASE("relativo: sin fechas comunes se declara");
    EquityCurve far;
    mk_curve(&a, &far, 0.0003, 500, D(2010, 1, 1));
    CHECK(bt_relative_stats(&a, &s, &far, &rs) != OK);

    arena_free(&a);
}

static void test_deflated_sharpe(void)
{
    TCASE("deflated Sharpe: probar mas configuraciones exige mas Sharpe");
    /* El mismo Sharpe observado vale menos cuanto mas hayas buscado. */
    double d1   = bt_deflated_sharpe(1.0, 2000, 1, 0.0, 3.0);
    double d10  = bt_deflated_sharpe(1.0, 2000, 10, 0.0, 3.0);
    double d100 = bt_deflated_sharpe(1.0, 2000, 100, 0.0, 3.0);
    CHECK(d1 > d10);
    CHECK(d10 > d100);

    TCASE("deflated Sharpe: un Sharpe alto con una sola prueba convence");
    CHECK(bt_deflated_sharpe(1.5, 2000, 1, 0.0, 3.0) > 0.95);

    TCASE("deflated Sharpe: un Sharpe mediocre tras 200 pruebas, no");
    CHECK(bt_deflated_sharpe(0.5, 1000, 200, 0.0, 3.0) < 0.95);

    TCASE("deflated Sharpe: la asimetria negativa penaliza");
    /* Una estrategia que gana poco a poco y pierde de golpe es peor que una
     * simetrica con el mismo Sharpe, y la formula lo recoge... pero SOLO por
     * encima del Sharpe esperado por azar. Por debajo, mas varianza acerca el
     * resultado al 50% en vez de alejarlo: ahi la formula dice "no se sabe",
     * no "es peor".
     *
     * Y por arriba tampoco vale cualquier valor: con un Sharpe muy alto las dos
     * probabilidades saturan en 1,0 y dejan de ser comparables en coma
     * flotante. El test usa un Sharpe justo por encima del umbral, que es donde
     * la correccion se nota. */
    double sym  = bt_deflated_sharpe(1.7, 2000, 10, 0.0, 3.0);
    double left = bt_deflated_sharpe(1.7, 2000, 10, -1.5, 8.0);
    CHECK(left < sym);
    CHECK(sym < 1.0);            /* si satura, el test no prueba nada */

    TCASE("deflated Sharpe: muestra insuficiente devuelve n/d");
    CHECK(IS_NA(bt_deflated_sharpe(1.0, 10, 1, 0.0, 3.0)));
    CHECK(IS_NA(bt_deflated_sharpe(NA_D, 2000, 1, 0.0, 3.0)));
}

static void test_trial_counter(void)
{
    const char *path = "data/test_bt.db";
    remove(path);
    Db db;
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);

    TCASE("contador de backtests: empieza en cero y persiste");
    CHECK_EQ_I(bt_trial_count(&db), 0);
    int n = 0;
    CHECK(bt_trial_count_increment(&db, &n) == OK);
    CHECK_EQ_I(n, 1);
    CHECK(bt_trial_count_increment(&db, &n) == OK);
    CHECK_EQ_I(n, 2);
    CHECK_EQ_I(bt_trial_count(&db), 2);

    db_close(&db);
    CHECK(db_open(&db, path) == OK);
    CHECK_EQ_I(bt_trial_count(&db), 2);   /* sobrevive al cierre */
    db_close(&db);

    remove(path);
    remove("data/test_bt.db-wal");
    remove("data/test_bt.db-shm");
}

int main(void)
{
    puts("test_backtest");
    test_costs();
    test_perf_stats();
    test_relative();
    test_deflated_sharpe();
    test_trial_counter();
    return TEST_REPORT();
}
