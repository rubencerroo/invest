/* Tests de data/: CSV, parser Stooq, esquema y round-trip de SQLite,
 * validador y clave de caché HTTP. No toca la red. */
#include "test_util.h"

#include "../src/core/mem.h"
#include "../src/data/csv.h"
#include "../src/data/db.h"
#include "../src/data/http.h"
#include "../src/data/src_stooq.h"
#include "../src/data/src_tiingo.h"
#include "../src/data/validate.h"

#include <stdlib.h>

static void test_csv(void)
{
    TCASE("csv: campos, comillas y CRLF");
    char buf[] = "a,b,c\r\n1,\"dos, con coma\",3\n,,\n\"con \"\"comillas\"\"\",x,9\n";
    CsvReader r;
    csv_init(&r, buf, sizeof buf - 1, ',');

    CHECK(csv_next(&r));
    CHECK_EQ_I(r.nfields, 3);
    CHECK_EQ_I(csv_col(&r, "B"), 1);            /* insensible a mayúsculas */
    CHECK_EQ_I(csv_col(&r, "zzz"), -1);

    CHECK(csv_next(&r));
    CHECK_EQ_I(r.nfields, 3);
    CHECK_EQ_S(csv_str(&r, 0), "1");
    CHECK_EQ_S(csv_str(&r, 1), "dos, con coma");
    double d = 0;
    CHECK(csv_f64(&r, 2, &d));
    CHECK_NEAR(d, 3.0, 1e-12);

    CHECK(csv_next(&r));                        /* fila totalmente vacía */
    CHECK_EQ_I(r.nfields, 3);
    CHECK(csv_str(&r, 0) == NULL);
    CHECK(!csv_f64(&r, 0, &d));

    CHECK(csv_next(&r));
    CHECK_EQ_S(csv_str(&r, 0), "con \"comillas\"");

    CHECK(!csv_next(&r));                       /* fin */

    TCASE("csv: rechaza numéricos con basura");
    char b2[] = "x\n12abc\n";
    csv_init(&r, b2, sizeof b2 - 1, ',');
    CHECK(csv_next(&r));
    CHECK(csv_next(&r));
    CHECK(!csv_f64(&r, 0, &d));
}

static void test_stooq_parse(void)
{
    Arena a;
    CHECK(arena_init(&a, 1u << 20, "test") == OK);

    TCASE("stooq: CSV bien formado");
    char csv[] =
        "Date,Open,High,Low,Close,Volume\n"
        "2024-01-02,10.0,10.5,9.8,10.2,1000\n"
        "2024-01-03,10.2,10.9,10.1,10.8,2000\n"
        "2024-01-04,10.8,11.0,10.5,10.6,1500\n";
    Bar *bars = NULL;
    size_t n = 0;
    CHECK(stooq_parse_csv(&a, csv, sizeof csv - 1, &bars, &n) == OK);
    CHECK_EQ_I(n, 3);
    CHECK_EQ_I(bars[0].d, date_from_ymd(2024, 1, 2));
    CHECK_NEAR(bars[0].close, 10.2, 1e-9);
    CHECK_EQ_I(bars[1].volume, 2000);
    CHECK(bars[0].adj_close != bars[0].adj_close);   /* NaN: Stooq no lo da */

    TCASE("stooq: filas corruptas se saltan, no rompen");
    char csv2[] =
        "Date,Open,High,Low,Close,Volume\n"
        "2024-01-02,10.0,10.5,9.8,10.2,1000\n"
        "basura\n"
        "2024-13-45,1,1,1,1,1\n"
        "2024-01-03,,,,10.8,\n";
    CHECK(stooq_parse_csv(&a, csv2, sizeof csv2 - 1, &bars, &n) == OK);
    CHECK_EQ_I(n, 2);
    CHECK_NEAR(bars[1].close, 10.8, 1e-9);
    CHECK_EQ_I(bars[1].volume, -1);                  /* volumen ausente */
    CHECK(bars[1].open != bars[1].open);             /* NaN, no 0 */

    TCASE("stooq: respuesta que no es CSV de precios");
    char bad[] = "No data\n";
    CHECK(stooq_parse_csv(&a, bad, sizeof bad - 1, &bars, &n) != OK);

    arena_free(&a);
}

static void test_tiingo_parse(void)
{
    Arena a;
    CHECK(arena_init(&a, 1u << 20, "test") == OK);

    TCASE("tiingo: columnas por nombre, no por posicion");
    /* Orden de columnas distinto al de Stooq a proposito: el parser busca por
     * nombre porque el proveedor puede reordenarlas sin avisar. */
    char csv[] =
        "date,close,high,low,open,volume,adjClose,adjHigh,adjLow,adjOpen,adjVolume,divCash,splitFactor\n"
        "2024-01-02,185.64,188.44,183.89,187.15,82488700,184.23,187.01,182.50,185.73,82488700,0.0,1.0\n"
        "2024-01-03,184.25,185.88,183.43,184.22,58414500,182.85,184.47,182.04,182.82,58414500,0.0,1.0\n";
    Bar *bars = NULL;
    size_t n = 0;
    CHECK(tiingo_parse_csv(&a, csv, sizeof csv - 1, &bars, &n) == OK);
    CHECK_EQ_I(n, 2);
    CHECK_EQ_I(bars[0].d, date_from_ymd(2024, 1, 2));
    CHECK_NEAR(bars[0].close, 185.64, 1e-9);
    CHECK_NEAR(bars[0].open, 187.15, 1e-9);
    CHECK_NEAR(bars[0].adj_close, 184.23, 1e-9);   /* esto es lo que Stooq no daba */
    CHECK_EQ_I(bars[1].volume, 58414500);

    TCASE("tiingo: acepta fecha con hora ISO");
    char csv2[] =
        "date,close,adjClose\n"
        "2024-01-02T00:00:00.000Z,185.64,184.23\n";
    CHECK(tiingo_parse_csv(&a, csv2, sizeof csv2 - 1, &bars, &n) == OK);
    CHECK_EQ_I(n, 1);
    CHECK_EQ_I(bars[0].d, date_from_ymd(2024, 1, 2));

    TCASE("tiingo: error JSON en vez de CSV");
    char err[] = "{\"detail\":\"Error: Invalid token.\"}";
    CHECK(tiingo_parse_csv(&a, err, sizeof err - 1, &bars, &n) != OK);

    TCASE("tiingo: sin token no se intenta la peticion");
    Db db;
    remove("data/test_tok.db");
    CHECK(db_open(&db, "data/test_tok.db") == OK);
    CHECK(db_migrate(&db) == OK);
    HttpConfig h;
    http_default_config(&h);
    Validator v;
    validate_init(&v);
    TiingoResult t;
    CHECK(tiingo_fetch_daily(&a, &db, &h, NULL, "AAPL", DATE_INVALID, &v, &t) == ERR_CONFIG);
    db_close(&db);
    remove("data/test_tok.db");
    remove("data/test_tok.db-wal");
    remove("data/test_tok.db-shm");

    arena_free(&a);
}

static void test_db(void)
{
    const char *path = "data/test_tmp.db";
    remove(path);
    remove("data/test_tmp.db-wal");
    remove("data/test_tmp.db-shm");

    Db db;
    TCASE("db: abrir y migrar");
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);
    CHECK_EQ_I(db_schema_version(&db), DB_SCHEMA_VERSION);
    CHECK(db_migrate(&db) == OK);               /* idempotente */

    TCASE("db: meta");
    char val[64];
    CHECK(db_meta_set(&db, "k", "v1") == OK);
    CHECK(db_meta_get(&db, "k", val, sizeof val) == OK);
    CHECK_EQ_S(val, "v1");
    CHECK(db_meta_set(&db, "k", "v2") == OK);   /* upsert */
    CHECK(db_meta_get(&db, "k", val, sizeof val) == OK);
    CHECK_EQ_S(val, "v2");
    CHECK(db_meta_get(&db, "no-existe", val, sizeof val) == ERR_NOTFOUND);

    TCASE("db: instrumentos");
    int64_t id = 0, id2 = 0;
    CHECK(db_instrument_upsert(&db, "TEST", "Test Inc", "stooq", "USD", "US", &id) == OK);
    CHECK(id > 0);
    CHECK(db_instrument_upsert(&db, "TEST", NULL, NULL, NULL, NULL, &id2) == OK);
    CHECK_EQ_I(id, id2);                        /* mismo ticker, mismo id */
    Instrument in;
    CHECK(db_instrument_get(&db, id, &in) == OK);
    CHECK_EQ_S(in.name, "Test Inc");            /* el upsert vacío no pisó el nombre */
    CHECK_EQ_S(in.currency, "USD");
    CHECK_EQ_S(in.status, "active");
    CHECK(db_instrument_id(&db, "NO-EXISTE", &id2) == ERR_NOTFOUND);

    TCASE("db: escritura y lectura de precios");
    Bar b[3];
    for (int i = 0; i < 3; i++) {
        b[i].d = date_from_ymd(2024, 1, 2 + i);
        b[i].open = 10.0 + i; b[i].high = 11.0 + i; b[i].low = 9.0 + i;
        b[i].close = 10.5 + i; b[i].adj_close = 0.0 / 0.0; b[i].volume = 100 * (i + 1);
    }
    CHECK(db_begin(&db) == OK);
    PriceWriter w;
    CHECK(price_writer_open(&w, &db, id, "test") == OK);
    for (int i = 0; i < 3; i++) CHECK(price_writer_add(&w, &b[i]) == OK);
    price_writer_close(&w);
    CHECK(db_commit(&db) == OK);

    CHECK_EQ_I(db_price_count(&db, id), 3);
    Date f = 0, l = 0;
    CHECK(db_price_range(&db, id, &f, &l) == OK);
    CHECK_EQ_I(f, b[0].d);
    CHECK_EQ_I(l, b[2].d);

    Arena a;
    CHECK(arena_init(&a, 1u << 20, "test") == OK);
    Bar *got = NULL;
    size_t n = 0;
    CHECK(db_price_load(&db, &a, id, 0, 0, &got, &n) == OK);
    CHECK_EQ_I(n, 3);
    CHECK_NEAR(got[1].close, 11.5, 1e-9);
    CHECK(got[1].adj_close != got[1].adj_close);   /* NULL -> NaN, no 0 */
    CHECK_EQ_I(got[2].volume, 300);

    TCASE("db: reingerir el mismo día actualiza, no duplica");
    b[1].close = 99.0;
    CHECK(db_begin(&db) == OK);
    CHECK(price_writer_open(&w, &db, id, "test2") == OK);
    CHECK(price_writer_add(&w, &b[1]) == OK);
    price_writer_close(&w);
    CHECK(db_commit(&db) == OK);
    CHECK_EQ_I(db_price_count(&db, id), 3);
    CHECK(db_price_load(&db, &a, id, 0, 0, &got, &n) == OK);
    CHECK_NEAR(got[1].close, 99.0, 1e-9);

    TCASE("db: rango filtrado");
    CHECK(db_price_load(&db, &a, id, b[1].d, b[1].d, &got, &n) == OK);
    CHECK_EQ_I(n, 1);

    TCASE("db: barra inválida se rechaza en la escritura");
    Bar bad = b[0];
    bad.close = -1.0;
    CHECK(db_begin(&db) == OK);
    CHECK(price_writer_open(&w, &db, id, "test") == OK);
    CHECK(price_writer_add(&w, &bad) == ERR_DATA);
    price_writer_close(&w);
    CHECK(db_commit(&db) == OK);

    arena_free(&a);
    db_close(&db);
    remove(path);
    remove("data/test_tmp.db-wal");
    remove("data/test_tmp.db-shm");
}

static void test_validator(void)
{
    const char *path = "data/test_val.db";
    remove(path);
    Db db;
    CHECK(db_open(&db, path) == OK);
    CHECK(db_migrate(&db) == OK);
    int64_t id = 0;
    CHECK(db_instrument_upsert(&db, "VAL", NULL, NULL, "USD", "US", &id) == OK);

    Validator v;
    validate_init(&v);

    Bar a1 = { date_from_ymd(2024,1,2), 10, 11, 9, 10, 0.0/0.0, 1000 };
    Bar a2 = { date_from_ymd(2024,1,3), 10, 11, 9, 10.5, 0.0/0.0, 1000 };

    TCASE("validate: barra normal pasa");
    CHECK(validate_bar(&v, &db, id, &a1, NULL) == OK);
    CHECK(validate_bar(&v, &db, id, &a2, &a1) == OK);
    CHECK_EQ_I(v.flags, 0);
    CHECK_EQ_I(v.rows_ok, 2);

    TCASE("validate: fecha no creciente se rechaza");
    Bar back = a1;
    CHECK(validate_bar(&v, &db, id, &back, &a2) == ERR_DATA);
    CHECK_EQ_I(v.rows_rejected, 1);

    TCASE("validate: salto de precio grande se marca pero se acepta");
    Bar jump = { date_from_ymd(2024,1,4), 10, 22, 9, 21.0, 0.0/0.0, 1000 };
    CHECK(validate_bar(&v, &db, id, &jump, &a2) == OK);
    CHECK(v.flags >= 1);

    TCASE("validate: cierre no positivo se rechaza");
    Bar zero = { date_from_ymd(2024,1,5), 1, 1, 1, 0.0, 0.0/0.0, 1 };
    CHECK(validate_bar(&v, &db, id, &zero, &jump) == ERR_DATA);

    TCASE("validate: las anomalías quedan registradas");
    CHECK(db_issue_count(&db) >= 2);

    db_close(&db);
    remove(path);
    remove("data/test_val.db-wal");
    remove("data/test_val.db-shm");
}

static void test_http_cache_key(void)
{
    TCASE("http: la clave de caché es estable y distingue URLs");
    char k1[32], k2[32], k3[32];
    http_cache_key("https://a.example/x", k1, sizeof k1);
    http_cache_key("https://a.example/x", k2, sizeof k2);
    http_cache_key("https://a.example/y", k3, sizeof k3);
    CHECK_EQ_S(k1, k2);
    CHECK(strcmp(k1, k3) != 0);
    CHECK_EQ_I(strlen(k1), 16);
}

int main(void)
{
    puts("test_data");
    test_csv();
    test_stooq_parse();
    test_tiingo_parse();
    test_db();
    test_validator();
    test_http_cache_key();
    return TEST_REPORT();
}
