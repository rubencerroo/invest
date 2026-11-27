/* Tests de la fase 3: asignacion de pesos, fiscalidad y reglas de rebalanceo. */
#include "test_util.h"

#include "../src/analytics/stats.h"
#include "../src/model/optimize.h"
#include "../src/portfolio/tax_es.h"

#include <stdlib.h>

#define NA_D (0.0 / 0.0)

/* Construye una covarianza a mano: vols dadas y correlacion constante. */
static void mk_cov(Arena *a, CovMatrix *c, const double *vol, size_t n, double rho)
{
    c->n = n;
    c->m = ARENA_ARR(a, double, n * n);
    c->vol = ARENA_ARR(a, double, n);
    c->shrinkage = 0;
    c->obs = 1000;
    c->obs_available = 1000;
    for (size_t i = 0; i < n; i++) c->vol[i] = vol[i];
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++)
            c->m[i * n + j] = (i == j) ? vol[i] * vol[i] : rho * vol[i] * vol[j];
}

static double wsum(const double *w, size_t n)
{
    double s = 0;
    for (size_t i = 0; i < n; i++) s += w[i];
    return s;
}

static void test_methods(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);

    double vol[4] = { 0.10, 0.20, 0.30, 0.40 };
    CovMatrix cov;
    mk_cov(&a, &cov, vol, 4, 0.3);

    OptConstraints c;
    opt_default_constraints(&c);
    c.max_weight = 1.0;        /* sin tope, para ver el metodo puro */
    c.min_weight = 0.0;
    c.max_sector_weight = 1.0;

    double w[4];

    TCASE("pesos: 1/N es exactamente 1/N");
    CHECK(opt_weights(&a, OPT_EQUAL, &cov, NULL, NULL, &c, w) == OK);
    for (int i = 0; i < 4; i++) CHECK_NEAR(w[i], 0.25, 1e-12);
    CHECK_NEAR(wsum(w, 4), 1.0, 1e-12);

    TCASE("pesos: inverse-vol pesa al reves que la volatilidad");
    CHECK(opt_weights(&a, OPT_INVVOL, &cov, NULL, NULL, &c, w) == OK);
    CHECK_NEAR(wsum(w, 4), 1.0, 1e-12);
    CHECK(w[0] > w[1]);
    CHECK(w[1] > w[2]);
    CHECK(w[2] > w[3]);
    /* Proporcional a 1/sigma: 1/0.1 : 1/0.2 = 2:1 exactamente. */
    CHECK_NEAR(w[0] / w[1], 2.0, 1e-9);
    CHECK_NEAR(w[0] / w[3], 4.0, 1e-9);

    TCASE("pesos: risk parity iguala las CONTRIBUCIONES al riesgo");
    CHECK(opt_weights(&a, OPT_RISKPARITY, &cov, NULL, NULL, &c, w) == OK);
    CHECK_NEAR(wsum(w, 4), 1.0, 1e-9);
    RiskDecomp rd;
    CHECK(cov_risk_decomp(&a, &cov, w, &rd) == OK);
    /* Esa es la definicion del metodo: si esto falla, no es risk parity. */
    for (int i = 0; i < 4; i++) CHECK_NEAR(rd.pct[i], 0.25, 1e-4);

    TCASE("pesos: HRP reparte y suma 1");
    CHECK(opt_weights(&a, OPT_HRP, &cov, NULL, NULL, &c, w) == OK);
    CHECK_NEAR(wsum(w, 4), 1.0, 1e-9);
    for (int i = 0; i < 4; i++) CHECK(w[i] > 0);
    /* Con correlacion uniforme, HRP tambien debe favorecer la baja volatilidad. */
    CHECK(w[0] > w[3]);

    TCASE("pesos: Markowitz sin retornos esperados = minima varianza");
    CHECK(opt_weights(&a, OPT_MARKOWITZ, &cov, NULL, NULL, &c, w) == OK);
    CHECK_NEAR(wsum(w, 4), 1.0, 1e-9);
    CHECK(w[0] > w[3]);        /* carga en el activo tranquilo */

    TCASE("pesos: Markowitz responde a los retornos esperados");
    double mu[4] = { 0.0, 0.0, 0.0, 0.10 };   /* el volatil ahora promete mucho */
    double w2[4];
    CHECK(opt_weights(&a, OPT_MARKOWITZ, &cov, mu, NULL, &c, w2) == OK);
    CHECK(w2[3] > w[3]);

    TCASE("pesos: todos los metodos dan pesos no negativos");
    for (int m = 0; m < OPT__COUNT; m++) {
        CHECK(opt_weights(&a, (OptMethod)m, &cov, NULL, NULL, &c, w) == OK);
        for (int i = 0; i < 4; i++) CHECK(w[i] >= -1e-12);
        CHECK_NEAR(wsum(w, 4), 1.0, 1e-9);
    }

    TCASE("pesos: nombres de metodo de ida y vuelta");
    for (int m = 0; m < OPT__COUNT; m++)
        CHECK_EQ_I(opt_method_parse(opt_method_name((OptMethod)m)), m);
    CHECK_EQ_I(opt_method_parse("no_existe"), OPT__COUNT);

    arena_free(&a);
}

static void test_hrp_clustering(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);

    /* Cuatro activos en dos bloques: {0,1} muy correlacionados entre si,
     * {2,3} tambien, y casi nada entre bloques. */
    size_t n = 4;
    CovMatrix cov;
    cov.n = n;
    cov.m = ARENA_ARR(&a, double, n * n);
    cov.vol = ARENA_ARR(&a, double, n);
    cov.shrinkage = 0; cov.obs = 1000; cov.obs_available = 1000;
    for (size_t i = 0; i < n; i++) cov.vol[i] = 0.20;

    double rho[4][4] = {
        { 1.00, 0.95, 0.05, 0.05 },
        { 0.95, 1.00, 0.05, 0.05 },
        { 0.05, 0.05, 1.00, 0.90 },
        { 0.05, 0.05, 0.90, 1.00 },
    };
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++)
            cov.m[i * n + j] = rho[i][j] * cov.vol[i] * cov.vol[j];

    TCASE("HRP: el clustering agrupa lo que se mueve junto");
    size_t order[4];
    CHECK(cluster_order(&a, &cov, order) == OK);
    /* Los dos bloques deben quedar contiguos en el orden del dendrograma:
     * es lo que hace que la biseccion recursiva reparta con sentido. */
    bool pair_a = (order[0] + order[1] == 1);      /* {0,1} juntos al principio */
    bool pair_b = (order[2] + order[3] == 5);      /* {2,3} juntos al final */
    bool pair_a2 = (order[2] + order[3] == 1);
    bool pair_b2 = (order[0] + order[1] == 5);
    CHECK((pair_a && pair_b) || (pair_a2 && pair_b2));

    TCASE("HRP: reparte a partes iguales entre bloques simetricos");
    OptConstraints c;
    opt_default_constraints(&c);
    c.max_weight = 1.0; c.min_weight = 0.0; c.max_sector_weight = 1.0;
    double w[4];
    CHECK(opt_weights(&a, OPT_HRP, &cov, NULL, NULL, &c, w) == OK);
    /* Con bloques simetricos, cada bloque se lleva ~la mitad. Esa es la gracia
     * de HRP frente a inverse-vol: tiene en cuenta la estructura. */
    double block1 = w[0] + w[1], block2 = w[2] + w[3];
    CHECK_NEAR(block1, 0.5, 0.05);
    CHECK_NEAR(block2, 0.5, 0.05);

    arena_free(&a);
}

static void test_constraints(void)
{
    Arena a;
    CHECK(arena_init(&a, 16u << 20, "test") == OK);

    OptConstraints c;
    opt_default_constraints(&c);
    c.max_weight = 0.30;
    c.min_weight = 0.0;
    c.max_sector_weight = 1.0;

    TCASE("restricciones: el tope por posicion se respeta");
    double w[5] = { 0.60, 0.20, 0.10, 0.05, 0.05 };
    CHECK(opt_apply_constraints(w, 5, NULL, &c) == OK);
    CHECK_NEAR(wsum(w, 5), 1.0, 1e-9);
    for (int i = 0; i < 5; i++) CHECK(w[i] <= 0.30 + 1e-9);

    TCASE("restricciones: el tope sectorial se respeta");
    double w2[4] = { 0.25, 0.25, 0.25, 0.25 };
    int sector[4] = { 1, 1, 2, 3 };
    c.max_weight = 1.0;
    c.max_sector_weight = 0.40;
    CHECK(opt_apply_constraints(w2, 4, sector, &c) == OK);
    CHECK_NEAR(wsum(w2, 4), 1.0, 1e-9);
    CHECK(w2[0] + w2[1] <= 0.40 + 1e-6);

    TCASE("restricciones: las posiciones testimoniales se eliminan");
    double w3[4] = { 0.90, 0.06, 0.03, 0.01 };
    c.max_weight = 1.0;
    c.max_sector_weight = 1.0;
    c.min_weight = 0.05;
    CHECK(opt_apply_constraints(w3, 4, NULL, &c) == OK);
    CHECK_NEAR(w3[2], 0.0, 1e-12);
    CHECK_NEAR(w3[3], 0.0, 1e-12);
    CHECK_NEAR(wsum(w3, 4), 1.0, 1e-9);

    TCASE("restricciones: un tope imposible se relaja en vez de romper la suma");
    /* 10 activos con tope del 5% no pueden sumar 1. */
    double w4[10];
    for (int i = 0; i < 10; i++) w4[i] = 0.1;
    c.max_weight = 0.05;
    c.min_weight = 0.0;
    CHECK(opt_apply_constraints(w4, 10, NULL, &c) == OK);
    CHECK_NEAR(wsum(w4, 10), 1.0, 1e-9);

    arena_free(&a);
}

static void test_tax_scale(void)
{
    TaxScale s;
    tax_es_default_scale(&s);

    TCASE("fiscal: tipos marginales en los limites de tramo");
    CHECK_NEAR(tax_marginal_rate(&s, 0), 0.19, 1e-12);
    CHECK_NEAR(tax_marginal_rate(&s, 599999), 0.19, 1e-12);
    CHECK_NEAR(tax_marginal_rate(&s, 600000), 0.21, 1e-12);   /* justo en 6.000 */
    CHECK_NEAR(tax_marginal_rate(&s, 4999999), 0.21, 1e-12);
    CHECK_NEAR(tax_marginal_rate(&s, 5000000), 0.23, 1e-12);  /* 50.000 */
    CHECK_NEAR(tax_marginal_rate(&s, 20000000), 0.27, 1e-12); /* 200.000 */
    CHECK_NEAR(tax_marginal_rate(&s, 30000000), 0.30, 1e-12); /* 300.000 */

    TCASE("fiscal: la cuota es POR TRAMOS, no al marginal");
    /* 10.000 EUR de ganancia desde cero:
     *   6.000 al 19% = 1.140
     *   4.000 al 21% =   840
     *   total        = 1.980 */
    CHECK_EQ_I(tax_on_gain(&s, 1000000, 0, 0), 198000);
    /* Si se aplicara el marginal del 21% a todo saldrian 2.100: mal. */
    CHECK(tax_on_gain(&s, 1000000, 0, 0) < 210000);

    TCASE("fiscal: la base ya acumulada empuja al tramo siguiente");
    /* Los mismos 10.000 pero con 6.000 ya acumulados: todo al 21% = 2.100 */
    CHECK_EQ_I(tax_on_gain(&s, 1000000, 0, 600000), 210000);

    TCASE("fiscal: las perdidas pendientes compensan euro a euro");
    CHECK_EQ_I(tax_on_gain(&s, 1000000, 1000000, 0), 0);
    CHECK_EQ_I(tax_on_gain(&s, 1000000, 400000, 0),
               tax_on_gain(&s, 600000, 0, 0));
    CHECK_EQ_I(tax_on_gain(&s, 1000000, 2000000, 0), 0);   /* sobran perdidas */

    TCASE("fiscal: sin ganancia no hay cuota");
    CHECK_EQ_I(tax_on_gain(&s, 0, 0, 0), 0);
    CHECK_EQ_I(tax_on_gain(&s, -500000, 0, 0), 0);
}

static void test_tax_other(void)
{
    TCASE("fiscal: retenciones en origen y formulario de convenio");
    /* Sin W-8BEN, EE. UU. retiene el 30%; con el, el 15%. Quince puntos. */
    CHECK_NEAR(tax_withholding_rate("US", false), 0.30, 1e-12);
    CHECK_NEAR(tax_withholding_rate("US", true), 0.15, 1e-12);
    CHECK_NEAR(tax_withholding_rate("GB", false), 0.00, 1e-12);
    CHECK_NEAR(tax_withholding_rate("CH", false), 0.35, 1e-12);
    CHECK_NEAR(tax_withholding_rate("XX", true), 0.15, 1e-12);   /* prudente */

    TCASE("fiscal: el dividend yield que cuenta es el NETO");
    /* Un 4% bruto suizo (35% de retencion) rinde menos que un 3,4% britanico. */
    double ch = tax_net_dividend_yield(0.04, "CH", false);
    double gb = tax_net_dividend_yield(0.034, "GB", false);
    CHECK_NEAR(ch, 0.026, 1e-9);
    CHECK_NEAR(gb, 0.034, 1e-9);
    CHECK(gb > ch);                       /* el bruto mayor rinde menos */
    CHECK(IS_NA(tax_net_dividend_yield(NA_D, "US", true)));

    TCASE("fiscal: impuesto sobre transacciones en la COMPRA");
    /* 10.000 EUR de una espanola grande: 0,2% = 20 EUR */
    CHECK_EQ_I(tax_itf_on_buy("ES", 1000000, 5e9), 2000);
    CHECK_EQ_I(tax_itf_on_buy("FR", 1000000, 5e9), 3000);
    CHECK_EQ_I(tax_itf_on_buy("IT", 1000000, 5e9), 1000);
    CHECK_EQ_I(tax_itf_on_buy("US", 1000000, 5e9), 0);
    /* Una espanola pequena no paga. */
    CHECK_EQ_I(tax_itf_on_buy("ES", 1000000, 1e8), 0);

    TCASE("fiscal: coste completo de una venta");
    TaxScale s;
    tax_es_default_scale(&s);
    LotBook b;
    lots_init(&b);
    /* 100 acciones compradas a 10,00; se venden 100 a 30,00 */
    CHECK(lots_buy(&b, date_from_ymd(2020, 1, 1), 100, 1000, 0) == OK);

    SaleCost sc;
    tax_sale_cost(&s, &b, 100, 3000, 100, 0.0025, 0, 0, false, &sc);
    CHECK_EQ_I(sc.gross_proceeds, 300000);        /* 3.000 EUR */
    CHECK_EQ_I(sc.commission, 100);
    CHECK_EQ_I(sc.fx_cost, 750);                  /* 0,25% de 3.000 */
    /* Plusvalia = 300.000 - 850 de costes - 100.000 de coste = 199.150 */
    CHECK_EQ_I(sc.realized_gain, 199150);
    CHECK(sc.tax_due > 0);
    CHECK_EQ_I(sc.net_proceeds,
               sc.gross_proceeds - sc.commission - sc.fx_cost - sc.tax_due);
    CHECK(sc.effective_drag > 0.10);              /* el impuesto pesa */

    TCASE("fiscal: vender en perdidas no genera cuota");
    LotBook b2;
    lots_init(&b2);
    CHECK(lots_buy(&b2, date_from_ymd(2020, 1, 1), 100, 3000, 0) == OK);
    tax_sale_cost(&s, &b2, 100, 1000, 100, 0.0, 0, 0, false, &sc);
    CHECK(sc.realized_gain < 0);
    CHECK_EQ_I(sc.tax_due, 0);

    TCASE("fiscal: la regla de 2 meses solo marca las ventas en PERDIDAS");
    /* Con ganancia, recomprar no bloquea nada. */
    tax_sale_cost(&s, &b, 100, 3000, 100, 0.0, 0, 0, true, &sc);
    CHECK(!sc.wash_sale_risk);
    tax_sale_cost(&s, &b2, 100, 1000, 100, 0.0, 0, 0, true, &sc);
    CHECK(sc.wash_sale_risk);
}

int main(void)
{
    puts("test_optimize");
    test_methods();
    test_hrp_clustering();
    test_constraints();
    test_tax_scale();
    test_tax_other();
    return TEST_REPORT();
}
