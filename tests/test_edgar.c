/* Tests de la capa fundamental: clasificación de periodos, conceptos y —lo más
 * importante— la resolución point-in-time de reexpresiones y cambios de tag.
 * Sin red: se escribe directamente en una base temporal. */
#include "test_util.h"

#include "../src/core/mem.h"
#include "../src/data/concepts.h"
#include "../src/data/db.h"
#include "../src/data/src_edgar.h"

#include <stdlib.h>

static void test_classify_period(void)
{
    TCASE("edgar: clasificacion de periodos por duracion");
    /* Sin start = saldo de balance. */
    CHECK_EQ_I(edgar_classify_period(DATE_INVALID, date_from_ymd(2024, 9, 28)), PT_INSTANT);

    /* Trimestre real de Apple: 2024-06-30 a 2024-09-28 = 91 dias. */
    CHECK_EQ_I(edgar_classify_period(date_from_ymd(2024, 6, 30), date_from_ymd(2024, 9, 28)),
               PT_QUARTER);
    CHECK_EQ_I(edgar_classify_period(date_from_ymd(2024, 1, 1), date_from_ymd(2024, 3, 31)),
               PT_QUARTER);

    /* Ejercicio completo. */
    CHECK_EQ_I(edgar_classify_period(date_from_ymd(2023, 10, 1), date_from_ymd(2024, 9, 28)),
               PT_ANNUAL);
    CHECK_EQ_I(edgar_classify_period(date_from_ymd(2024, 1, 1), date_from_ymd(2024, 12, 31)),
               PT_ANNUAL);

    /* Acumulados: seis y nueve meses. Si estos colaran como trimestre o como
     * año, las series quedarian infladas sin que nada avisara. */
    CHECK_EQ_I(edgar_classify_period(date_from_ymd(2024, 1, 1), date_from_ymd(2024, 6, 30)),
               PT_YTD);
    CHECK_EQ_I(edgar_classify_period(date_from_ymd(2024, 1, 1), date_from_ymd(2024, 9, 30)),
               PT_YTD);
}

static void test_concepts(void)
{
    TCASE("conceptos: tabla coherente");
    size_t n = 0;
    const ConceptDef *c = concepts_all(&n);
    CHECK(n >= 35);

    for (size_t i = 0; i < n; i++) {
        CHECK(c[i].name && *c[i].name);
        CHECK(c[i].desc && *c[i].desc);
        CHECK(c[i].tags && c[i].tags[0]);          /* al menos un tag */
        CHECK(c[i].taxonomy && *c[i].taxonomy);
        /* Nombres unicos: un duplicado haria que concept_by_name mintiera. */
        for (size_t j = i + 1; j < n; j++)
            CHECK(strcmp(c[i].name, c[j].name) != 0);
    }

    TCASE("conceptos: busqueda por nombre");
    const ConceptDef *rev = concept_by_name("revenue");
    CHECK(rev != NULL);
    CHECK_EQ_I(rev->kind, CK_DURATION);
    CHECK_EQ_S(rev->tags[0], "RevenueFromContractWithCustomerExcludingAssessedTax");
    CHECK_EQ_I(concept_by_name("assets")->kind, CK_INSTANT);
    CHECK(concept_by_name("no_existe") == NULL);
    CHECK(concept_by_name(NULL) == NULL);
}

static Fact mk(const char *end, const char *filed, double val, int rank, const char *tag)
{
    Fact f;
    memset(&f, 0, sizeof f);
    date_parse(end, &f.period_end);
    date_parse(filed, &f.filed);
    f.val = val;
    f.tag_rank = rank;
    f.ptype = PT_ANNUAL;
    f.period_start = f.period_end - 364;
    snprintf(f.unit, sizeof f.unit, "USD");
    snprintf(f.tag, sizeof f.tag, "%s", tag);
    snprintf(f.fp, sizeof f.fp, "FY");
    snprintf(f.form, sizeof f.form, "10-K");
    return f;
}

/* No se puede tomar la direccion del retorno de mk(); se pasa por valor. */
static Err addf(FactWriter *w, const char *concept, Fact f)
{
    return fact_writer_add(w, concept, &f);
}

static void test_point_in_time(void)
{
    const char *path = "data/test_pit.db";
    remove(path);
    Db db;
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);
    CHECK_EQ_I(db_schema_version(&db), DB_SCHEMA_VERSION);

    int64_t id = 0;
    CHECK(db_instrument_upsert(&db, "PIT", NULL, NULL, "USD", "US", &id) == OK);

    /* Escenario real: el ejercicio 2020 se publica en 2021 con 100, y en 2022
     * se REEXPRESA a 90. Un sistema que guarde solo el ultimo valor usaria 90
     * al backtestear 2021, una cifra que en 2021 nadie conocia. */
    CHECK(db_begin(&db) == OK);
    FactWriter w;
    CHECK(fact_writer_open(&w, &db, id) == OK);
    CHECK(addf(&w, "revenue", mk("2020-12-31", "2021-02-15", 100.0, 0, "Revenues")) == OK);
    CHECK(addf(&w, "revenue", mk("2020-12-31", "2022-02-15",  90.0, 0, "Revenues")) == OK);
    CHECK(addf(&w, "revenue", mk("2021-12-31", "2022-02-15", 120.0, 0, "Revenues")) == OK);
    fact_writer_close(&w);
    CHECK(db_commit(&db) == OK);

    Arena a;
    CHECK(arena_init(&a, 1u << 20, "test") == OK);
    Fact *f = NULL;
    size_t n = 0;

    TCASE("PIT: en 2021 solo se ve el dato original y solo el ejercicio cerrado");
    Date t2021 = date_from_ymd(2021, 6, 1);
    CHECK(db_fact_series(&db, &a, id, "revenue", PT_ANNUAL, t2021, &f, &n) == OK);
    CHECK_EQ_I(n, 1);
    CHECK_NEAR(f[0].val, 100.0, 1e-9);           /* NO la reexpresion de 2022 */

    TCASE("PIT: hoy se ve la reexpresion y los dos ejercicios");
    CHECK(db_fact_series(&db, &a, id, "revenue", PT_ANNUAL, 0, &f, &n) == OK);
    CHECK_EQ_I(n, 2);
    CHECK_NEAR(f[0].val, 90.0, 1e-9);            /* ahora si, el valor corregido */
    CHECK_NEAR(f[1].val, 120.0, 1e-9);
    CHECK(f[0].period_end < f[1].period_end);    /* orden ascendente */

    TCASE("PIT: antes de cualquier publicacion, nada");
    CHECK(db_fact_series(&db, &a, id, "revenue", PT_ANNUAL,
                         date_from_ymd(2020, 12, 31), &f, &n) == OK);
    CHECK_EQ_I(n, 0);

    TCASE("PIT: latest devuelve el periodo mas reciente conocido");
    Fact one;
    CHECK(db_fact_latest(&db, id, "revenue", PT_ANNUAL, t2021, &one) == OK);
    CHECK_NEAR(one.val, 100.0, 1e-9);
    CHECK(db_fact_latest(&db, id, "revenue", PT_ANNUAL, 0, &one) == OK);
    CHECK_NEAR(one.val, 120.0, 1e-9);
    CHECK(db_fact_latest(&db, id, "revenue", PT_ANNUAL,
                         date_from_ymd(2019, 1, 1), &one) == ERR_NOTFOUND);
    CHECK(db_fact_latest(&db, id, "no_tal_concepto", PT_ANNUAL, 0, &one) == ERR_NOTFOUND);

    TCASE("PIT: a igual fecha de publicacion gana el tag de mejor prioridad");
    CHECK(db_begin(&db) == OK);
    CHECK(fact_writer_open(&w, &db, id) == OK);
    /* Mismo periodo y mismo filed, dos tags distintos: rank 2 primero. */
    CHECK(addf(&w, "cogs", mk("2022-12-31", "2023-02-15", 55.0, 2, "CostOfGoodsSold")) == OK);
    CHECK(addf(&w, "cogs", mk("2022-12-31", "2023-02-15", 50.0, 0, "CostOfGoodsAndServicesSold")) == OK);
    fact_writer_close(&w);
    CHECK(db_commit(&db) == OK);
    CHECK(db_fact_series(&db, &a, id, "cogs", PT_ANNUAL, 0, &f, &n) == OK);
    CHECK_EQ_I(n, 1);
    CHECK_NEAR(f[0].val, 50.0, 1e-9);
    CHECK_EQ_S(f[0].tag, "CostOfGoodsAndServicesSold");

    TCASE("PIT: los tipos de periodo no se mezclan");
    CHECK(db_fact_series(&db, &a, id, "revenue", PT_QUARTER, 0, &f, &n) == OK);
    CHECK_EQ_I(n, 0);
    CHECK(db_fact_series(&db, &a, id, "revenue", PT_INSTANT, 0, &f, &n) == OK);
    CHECK_EQ_I(n, 0);

    TCASE("PIT: reingerir lo mismo es idempotente");
    int64_t before = db_fact_count(&db, id);
    CHECK(db_begin(&db) == OK);
    CHECK(fact_writer_open(&w, &db, id) == OK);
    CHECK(addf(&w, "revenue", mk("2020-12-31", "2021-02-15", 100.0, 0, "Revenues")) == OK);
    fact_writer_close(&w);
    CHECK(db_commit(&db) == OK);
    CHECK_EQ_I(db_fact_count(&db, id), before);

    TCASE("PIT: hechos invalidos se rechazan");
    CHECK(db_begin(&db) == OK);
    CHECK(fact_writer_open(&w, &db, id) == OK);
    Fact bad = mk("2022-12-31", "2023-02-15", 1.0, 0, "X");
    bad.filed = DATE_INVALID;
    CHECK(fact_writer_add(&w, "revenue", &bad) == ERR_DATA);
    bad = mk("2022-12-31", "2023-02-15", 1.0, 0, "X");
    bad.val = 0.0 / 0.0;
    CHECK(fact_writer_add(&w, "revenue", &bad) == ERR_DATA);
    fact_writer_close(&w);
    CHECK(db_commit(&db) == OK);

    arena_free(&a);
    db_close(&db);
    remove(path);
    remove("data/test_pit.db-wal");
    remove("data/test_pit.db-shm");
}

static void test_migration_v1_to_v2(void)
{
    TCASE("db: migracion v1 -> v2 conserva los datos");
    const char *path = "data/test_mig.db";
    remove(path);

    Db db;
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);

    int64_t id = 0;
    CHECK(db_instrument_upsert(&db, "MIG", "Nombre", NULL, "USD", "US", &id) == OK);
    Bar b = { date_from_ymd(2024,1,2), 1, 2, 0.5, 1.5, 1.5, 100 };
    CHECK(db_begin(&db) == OK);
    PriceWriter pw;
    CHECK(price_writer_open(&pw, &db, id, "test") == OK);
    CHECK(price_writer_add(&pw, &b) == OK);
    price_writer_close(&pw);
    CHECK(db_commit(&db) == OK);
    db_close(&db);

    /* Reabrir: migrar de nuevo no debe tocar nada. */
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);
    CHECK_EQ_I(db_schema_version(&db), DB_SCHEMA_VERSION);
    CHECK_EQ_I(db_price_count(&db, id), 1);
    Instrument in;
    CHECK(db_instrument_get(&db, id, &in) == OK);
    CHECK_EQ_S(in.name, "Nombre");
    CHECK_EQ_I(db_fact_count(&db, id), 0);

    TCASE("db: CIK");
    CHECK(db_instrument_set_cik(&db, "MIG", "0000123456", NULL) == OK);
    char cik[16];
    CHECK(db_instrument_cik(&db, id, cik, sizeof cik) == OK);
    CHECK_EQ_S(cik, "0000123456");
    CHECK(db_instrument_get(&db, id, &in) == OK);
    CHECK_EQ_S(in.name, "Nombre");            /* set_cik no pisa el nombre */

    db_close(&db);
    remove(path);
    remove("data/test_mig.db-wal");
    remove("data/test_mig.db-shm");
}

int main(void)
{
    puts("test_edgar");
    test_classify_period();
    test_concepts();
    test_point_in_time();
    test_migration_v1_to_v2();
    return TEST_REPORT();
}
