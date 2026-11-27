/* Tests de cartera: lotes FIFO, reconstruccion del libro y covarianza.
 * Los numeros de los lotes estan calculados a mano en los comentarios: es
 * contabilidad, y aqui un error de un centimo es un error. */
#include "test_util.h"

#include "../src/analytics/cov.h"
#include "../src/portfolio/book.h"
#include "../src/portfolio/lots.h"

#include <stdlib.h>

#define NA_D (0.0 / 0.0)

static Date D(int y, int m, int d) { return date_from_ymd(y, m, d); }

static void test_lots_fifo(void)
{
    LotBook b;
    lots_init(&b);

    TCASE("lotes: una compra");
    /* 100 acciones a 10,00 con 5,00 de comision -> coste unitario 10,05 */
    CHECK(lots_buy(&b, D(2020, 1, 1), 100, 1000, 500) == OK);
    CHECK_NEAR(lots_qty(&b), 100.0, 1e-9);
    CHECK_EQ_I(lots_cost_basis(&b), 100500);      /* 1.005,00 EUR */
    CHECK_EQ_I(lots_avg_cost(&b), 1005);

    TCASE("lotes: segunda compra a otro precio");
    /* 50 a 20,00 sin comision -> el libro tiene 150 acciones */
    CHECK(lots_buy(&b, D(2021, 6, 1), 50, 2000, 0) == OK);
    CHECK_NEAR(lots_qty(&b), 150.0, 1e-9);
    CHECK_EQ_I(lots_cost_basis(&b), 100500 + 100000);
    /* Coste medio = 200.500 / 150 = 1.336,67 centimos */
    CHECK_EQ_I(lots_avg_cost(&b), 1337);

    TCASE("lotes: venta parcial consume el lote MAS ANTIGUO");
    /* Vender 60 a 30,00 con 5,00 de comision.
     * FIFO -> salen del lote de 2020 a 10,05
     * Ingreso  = 60 * 3000 - 500        = 179.500
     * Coste    = 60 * 1005              =  60.300
     * Plusvalia                          = 119.200 */
    SaleResult sr;
    CHECK(lots_sell(&b, D(2022, 1, 1), 60, 3000, 500, &sr) == OK);
    CHECK_EQ_I(sr.proceeds, 179500);
    CHECK_EQ_I(sr.cost_basis, 60300);
    CHECK_EQ_I(sr.gain, 119200);
    CHECK_EQ_I(sr.lots_touched, 1);
    CHECK(sr.partial);
    CHECK_NEAR(lots_qty(&b), 90.0, 1e-9);

    TCASE("lotes: una venta puede atravesar VARIOS lotes");
    /* Quedan 40 del lote viejo (10,05) y 50 del nuevo (20,00).
     * Vender 60 -> 40 del viejo + 20 del nuevo
     * Coste = 40*1005 + 20*2000 = 40.200 + 40.000 = 80.200 */
    CHECK(lots_sell(&b, D(2023, 1, 1), 60, 2500, 0, &sr) == OK);
    CHECK_EQ_I(sr.cost_basis, 80200);
    CHECK_EQ_I(sr.proceeds, 150000);
    CHECK_EQ_I(sr.gain, 69800);
    CHECK_EQ_I(sr.lots_touched, 2);
    CHECK_NEAR(lots_qty(&b), 30.0, 1e-9);
    /* Y el lote viejo ya no existe: lo que queda es del nuevo, a 20,00 */
    CHECK_EQ_I(lots_avg_cost(&b), 2000);

    TCASE("lotes: la antiguedad se informa correctamente");
    CHECK(sr.days_held_min >= 0);
    CHECK(sr.days_held_max >= sr.days_held_min);

    TCASE("lotes: vender mas de lo que hay se rechaza");
    LotBook prev = b;
    CHECK(lots_sell(&b, D(2023, 6, 1), 1000, 2500, 0, &sr) == ERR_DATA);
    CHECK_NEAR(lots_qty(&b), lots_qty(&prev), 1e-12);   /* y no toca el libro */

    TCASE("lotes: vender todo deja el libro vacio");
    CHECK(lots_sell(&b, D(2023, 6, 1), 30, 2500, 0, &sr) == OK);
    CHECK_NEAR(lots_qty(&b), 0.0, 1e-9);
    CHECK_EQ_I(lots_cost_basis(&b), 0);
    CHECK(!sr.partial);
}

static void test_lots_simulation_and_splits(void)
{
    LotBook b;
    lots_init(&b);
    CHECK(lots_buy(&b, D(2020, 1, 1), 100, 1000, 0) == OK);
    CHECK(lots_buy(&b, D(2021, 1, 1), 100, 2000, 0) == OK);

    TCASE("lotes: simular una venta NO modifica el libro");
    /* Esta funcion la llama el motor de decision: si tuviera efectos
     * secundarios, preguntar "cuanto me costaria vender" ejecutaria la venta. */
    double qty_before = lots_qty(&b);
    Cents cost_before = lots_cost_basis(&b);
    /* Vender 150 a 30,00: coste FIFO = 100*1000 + 50*2000 = 200.000
     * Ingreso = 150*3000 = 450.000 -> plusvalia 250.000 */
    Cents g = lots_gain_if_sold(&b, 150, 3000, 0);
    CHECK_EQ_I(g, 250000);
    CHECK_NEAR(lots_qty(&b), qty_before, 1e-12);
    CHECK_EQ_I(lots_cost_basis(&b), cost_before);

    TCASE("lotes: la simulacion coincide con la venta real");
    SaleResult sr;
    CHECK(lots_sell(&b, D(2022, 1, 1), 150, 3000, 0, &sr) == OK);
    CHECK_EQ_I(sr.gain, g);

    TCASE("lotes: un split no crea ni destruye valor");
    LotBook s;
    lots_init(&s);
    CHECK(lots_buy(&s, D(2020, 1, 1), 100, 1000, 0) == OK);
    Cents before = lots_cost_basis(&s);
    CHECK(lots_split(&s, 2.0) == OK);              /* 2x1 */
    CHECK_NEAR(lots_qty(&s), 200.0, 1e-9);
    CHECK_EQ_I(lots_cost_basis(&s), before);       /* el coste TOTAL no cambia */
    CHECK_EQ_I(lots_avg_cost(&s), 500);            /* el unitario se parte */

    TCASE("lotes: latente a un precio dado");
    /* 200 acciones a coste 5,00, precio 8,00 -> latente = 200*(800-500) */
    CHECK_EQ_I(lots_unrealized(&s, 800), 60000);
    CHECK_EQ_I(lots_unrealized(&s, 500), 0);
    CHECK(lots_unrealized(&s, 400) < 0);
}

/* ------------------------------------------------------------------ libro --- */

static int64_t mk_instrument(Db *db, const char *ticker)
{
    int64_t id = 0;
    CHECK(db_instrument_upsert(db, ticker, ticker, NULL, "EUR", "ES", &id) == OK);
    return id;
}

static void add_tx(Db *db, int64_t iid, const char *ticker, TxKind k,
                   Date d, double qty, Cents price, Cents fees, Cents tax)
{
    Tx t;
    memset(&t, 0, sizeof t);
    t.instrument_id = iid;
    snprintf(t.ticker, sizeof t.ticker, "%s", ticker ? ticker : "");
    t.kind = k;
    t.d = d;
    t.qty = qty;
    t.price = price;
    t.fees = fees;
    t.tax = tax;
    t.fx = 1.0;
    t.ratio = 0;
    snprintf(t.currency, sizeof t.currency, "EUR");
    CHECK(book_tx_add(db, &t) == OK);
}

static void test_book(void)
{
    const char *path = "data/test_book.db";
    remove(path);
    Db db;
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);

    int64_t aaa = mk_instrument(&db, "AAA");
    int64_t bbb = mk_instrument(&db, "BBB");

    /* Precios para valorar: AAA a 30,00 y BBB a 5,00 */
    Bar bar;
    memset(&bar, 0, sizeof bar);
    CHECK(db_begin(&db) == OK);
    PriceWriter pw;
    CHECK(price_writer_open(&pw, &db, aaa, "test") == OK);
    bar.d = D(2024, 12, 31); bar.close = 30.0; bar.adj_close = 30.0; bar.volume = 1000;
    CHECK(price_writer_add(&pw, &bar) == OK);
    price_writer_close(&pw);
    CHECK(price_writer_open(&pw, &db, bbb, "test") == OK);
    bar.close = 5.0; bar.adj_close = 5.0;
    CHECK(price_writer_add(&pw, &bar) == OK);
    price_writer_close(&pw);
    CHECK(db_commit(&db) == OK);

    add_tx(&db, 0,   NULL,  TX_DEPOSIT,  D(2020, 1, 1), 0, 1000000, 0, 0);  /* 10.000 */
    add_tx(&db, aaa, "AAA", TX_BUY,      D(2020, 2, 1), 100, 1000, 500, 0);
    add_tx(&db, bbb, "BBB", TX_BUY,      D(2020, 3, 1), 200,  400, 500, 0);
    add_tx(&db, aaa, "AAA", TX_BUY,      D(2021, 2, 1), 100, 2000, 0, 0);
    add_tx(&db, aaa, "AAA", TX_DIVIDEND, D(2021, 6, 1), 0,   5000, 0, 750);
    add_tx(&db, aaa, "AAA", TX_SELL,     D(2022, 2, 1), 60,  3000, 500, 0);

    Arena a;
    CHECK(arena_init(&a, 8u << 20, "test") == OK);
    Portfolio pf;
    CHECK(book_build(&a, &db, D(2024, 12, 31), &pf) == OK);

    TCASE("libro: posiciones reconstruidas desde las operaciones");
    CHECK_EQ_I(pf.n, 2);
    CHECK_EQ_I(pf.n_tx, 6);
    CHECK_EQ_I(pf.first_tx, D(2020, 1, 1));

    const PosView *pa = NULL, *pb = NULL;
    for (size_t i = 0; i < pf.n; i++) {
        if (strcmp(pf.pos[i].ticker, "AAA") == 0) pa = &pf.pos[i];
        if (strcmp(pf.pos[i].ticker, "BBB") == 0) pb = &pf.pos[i];
    }
    CHECK(pa && pb);
    CHECK_NEAR(lots_qty(&pa->lots), 140.0, 1e-9);   /* 100 + 100 - 60 */
    CHECK_NEAR(lots_qty(&pb->lots), 200.0, 1e-9);

    TCASE("libro: plusvalia realizada con criterio FIFO");
    /* La venta de 60 sale del lote de 2020 a 10,05 (comision incluida):
     * 60*3000 - 500 - 60*1005 = 180.000 - 500 - 60.300 = 119.200 */
    CHECK_EQ_I(pa->realized_gain, 119200);
    CHECK_EQ_I(pf.realized_total, 119200);

    TCASE("libro: dividendos netos de retencion");
    CHECK_EQ_I(pa->dividends, 5000 - 750);
    CHECK_EQ_I(pf.dividends_total, 4250);

    TCASE("libro: valoracion y pesos");
    /* AAA: 140 a 30,00 = 420.000 ; BBB: 200 a 5,00 = 100.000 */
    CHECK_EQ_I(pa->market_value, 420000);
    CHECK_EQ_I(pb->market_value, 100000);
    CHECK_EQ_I(pf.market_value, 520000);
    CHECK_NEAR(pa->weight + pb->weight, 1.0, 1e-9);
    CHECK_NEAR(pa->weight, 420000.0 / 520000.0, 1e-9);

    TCASE("libro: el efectivo cuadra con los movimientos");
    /* +1.000.000 deposito
     * -100*1000 - 500  = -100.500   (compra AAA 2020)
     * -200*400  - 500  =  -80.500   (compra BBB)
     * -100*2000        = -200.000   (compra AAA 2021)
     * +5000 - 750      =   +4.250   (dividendo neto)
     * +60*3000 - 500   = +179.500   (venta)
     * total            =  802.750 */
    CHECK_EQ_I(pf.cash, 802750);
    CHECK_EQ_I(pf.total_value, 802750 + 520000);
    CHECK_EQ_I(pf.contributed, 1000000);
    CHECK_EQ_I(pf.fees_total, 1500);

    TCASE("libro: el latente cuadra con coste y valor");
    CHECK_EQ_I(pf.unrealized, pf.market_value - pf.cost_basis);

    TCASE("libro: as-of anterior ve menos operaciones");
    Portfolio pf2;
    CHECK(book_build(&a, &db, D(2020, 12, 31), &pf2) == OK);
    CHECK_EQ_I(pf2.n_tx, 3);                 /* deposito + 2 compras */
    CHECK_EQ_I(pf2.realized_total, 0);       /* la venta es de 2022 */
    CHECK_NEAR(lots_qty(&pf2.pos[0].lots), 100.0, 1e-9);

    TCASE("fiscal: el coste FIFO viene de la compra antigua");
    TaxYear ty;
    CHECK(book_tax_year(&a, &db, 2022, &ty) == OK);
    CHECK_EQ_I(ty.gains, 119200);
    CHECK_EQ_I(ty.losses, 0);
    CHECK_EQ_I(ty.net, 119200);
    CHECK_EQ_I(ty.n_sales, 1);

    TCASE("fiscal: el ano del dividendo es el suyo, no otro");
    CHECK(book_tax_year(&a, &db, 2021, &ty) == OK);
    CHECK_EQ_I(ty.dividends_gross, 5000);
    CHECK_EQ_I(ty.withheld, 750);
    CHECK_EQ_I(ty.n_sales, 0);
    CHECK(book_tax_year(&a, &db, 2023, &ty) == OK);
    CHECK_EQ_I(ty.dividends_gross, 0);
    CHECK_EQ_I(ty.net, 0);

    arena_free(&a);
    db_close(&db);
    remove(path);
    remove("data/test_book.db-wal");
    remove("data/test_book.db-shm");
}

/* ------------------------------------------------------------- covarianza --- */

static void mk_series(Arena *a, RetSeries *s, const double *rets, size_t n, Date start)
{
    s->d  = ARENA_ARR(a, Date, n + 1);
    s->px = ARENA_ARR(a, double, n + 1);
    s->r  = ARENA_ARR(a, double, n + 1);
    s->n  = n + 1;
    s->d[0] = start; s->px[0] = 100.0; s->r[0] = NA_D;
    for (size_t i = 0; i < n; i++) {
        s->d[i + 1] = start + (Date)i + 1;
        s->px[i + 1] = s->px[i] * (1.0 + rets[i]);
        s->r[i + 1] = rets[i];
    }
}

static void test_cov(void)
{
    Arena a;
    CHECK(arena_init(&a, 32u << 20, "test") == OK);
    Date t0 = D(2020, 1, 1);
    const size_t N = 300;

    /* Tres activos: A y B identicos (correlacion 1), C el opuesto de A. */
    double ra[300], rb[300], rc[300];
    unsigned seed = 12345;
    for (size_t i = 0; i < N; i++) {
        seed = seed * 1103515245u + 12345u;
        double u = (double)((seed >> 16) & 0x7fff) / 32767.0 - 0.5;
        ra[i] = u * 0.04;
        rb[i] = ra[i];
        rc[i] = -ra[i];
    }
    RetSeries s[3];
    mk_series(&a, &s[0], ra, N, t0);
    mk_series(&a, &s[1], rb, N, t0);
    mk_series(&a, &s[2], rc, N, t0);

    CovMatrix cov;
    TCASE("covarianza: correlaciones extremas se recuperan");
    CHECK(cov_build(&a, s, 3, false, 0, &cov) == OK);
    CHECK_EQ_I(cov.n, 3);
    CHECK_EQ_I(cov.obs, N);
    CHECK_NEAR(cov_corr(&cov, 0, 1), 1.0, 1e-9);
    CHECK_NEAR(cov_corr(&cov, 0, 2), -1.0, 1e-9);
    CHECK_NEAR(cov_corr(&cov, 0, 0), 1.0, 1e-9);
    CHECK(cov.vol[0] > 0);
    CHECK_NEAR(cov.vol[0], cov.vol[1], 1e-9);
    CHECK_EQ_I(cov.shrinkage, 0);            /* sin shrinkage pedido */

    TCASE("covarianza: simetrica y semidefinida positiva");
    for (size_t i = 0; i < 3; i++)
        for (size_t j = 0; j < 3; j++)
            CHECK_NEAR(cov_at(&cov, i, j), cov_at(&cov, j, i), 1e-15);
    CHECK(cov_is_psd(&a, &cov));

    TCASE("covarianza: con A y C opuestos, 50/50 casi elimina el riesgo");
    double w_hedge[3] = { 0.5, 0.0, 0.5 };
    CHECK(cov_portfolio_vol(&cov, w_hedge) < 1e-6);
    double w_double[3] = { 0.5, 0.5, 0.0 };
    CHECK(cov_portfolio_vol(&cov, w_double) > 0.05);

    TCASE("covarianza: el shrinkage queda en [0,1] y mantiene la PSD");
    CovMatrix cs;
    CHECK(cov_build(&a, s, 3, true, 0, &cs) == OK);
    CHECK(cs.shrinkage >= 0.0 && cs.shrinkage <= 1.0);
    CHECK(cov_is_psd(&a, &cs));

    TCASE("covarianza: la ventana se queda con lo MAS RECIENTE");
    CovMatrix cw;
    CHECK(cov_build(&a, s, 3, false, 100, &cw) == OK);
    CHECK_EQ_I(cw.obs, 100);
    CHECK_EQ_I(cw.obs_available, N);

    TCASE("descomposicion: las contribuciones suman la volatilidad total");
    /* Identidad de Euler: sum(w_i * MCR_i) = sigma_p exactamente. Si esto
     * falla, la tabla de contribuciones al riesgo esta mintiendo. */
    double w[3] = { 0.5, 0.3, 0.2 };
    RiskDecomp rd;
    CHECK(cov_risk_decomp(&a, &cov, w, &rd) == OK);
    double sum_ctr = 0, sum_pct = 0;
    for (size_t i = 0; i < 3; i++) { sum_ctr += rd.ctr[i]; sum_pct += rd.pct[i]; }
    CHECK_NEAR(sum_ctr, rd.port_vol, 1e-12);
    CHECK_NEAR(sum_pct, 1.0, 1e-12);
    CHECK_NEAR(rd.port_vol, cov_portfolio_vol(&cov, w), 1e-15);

    TCASE("descomposicion: concentracion y diversificacion");
    /* Posiciones efectivas de (0.5,0.3,0.2) = 1/0.38 = 2.63 */
    CHECK_NEAR(rd.effective_n, 1.0 / (0.25 + 0.09 + 0.04), 1e-9);
    CHECK(rd.diversification_ratio >= 1.0 - 1e-9);
    CHECK(rd.vol_if_stressed > 0);

    TCASE("covarianza: pocas observaciones comunes se rechaza");
    double few[30];
    for (int i = 0; i < 30; i++) few[i] = 0.01;
    RetSeries s2[2];
    mk_series(&a, &s2[0], few, 30, t0);
    mk_series(&a, &s2[1], few, 30, t0);
    CovMatrix bad;
    CHECK(cov_build(&a, s2, 2, false, 0, &bad) != OK);

    arena_free(&a);
}

int main(void)
{
    puts("test_portfolio");
    test_lots_fifo();
    test_lots_simulation_and_splits();
    test_book();
    test_cov();
    return TEST_REPORT();
}
