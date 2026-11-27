/* Tests del parser JSON y del adaptador Yahoo. No toca la red. */
#include "test_util.h"

#include "../src/core/mem.h"
#include "../src/data/json.h"
#include "../src/data/src_yahoo.h"

#include <stdlib.h>
#include <string.h>

/* json_parse modifica el buffer in-place, así que cada test necesita el suyo. */
static const JsonVal *parse(Arena *a, const char *text)
{
    char *buf = arena_strdup(a, text);
    const JsonVal *root = NULL;
    if (!buf) return NULL;
    return json_parse(a, buf, strlen(buf), &root) == OK ? root : NULL;
}

static void test_json_basics(void)
{
    Arena a;
    CHECK(arena_init(&a, 4u << 20, "test") == OK);

    TCASE("json: tipos escalares");
    const JsonVal *v = parse(&a, "{\"n\":42.5,\"s\":\"hola\",\"t\":true,\"f\":false,\"z\":null}");
    CHECK(v != NULL);
    double d = 0;
    CHECK(json_num(json_get(v, "n"), &d));
    CHECK_NEAR(d, 42.5, 1e-12);
    CHECK_EQ_S(json_str(json_get(v, "s")), "hola");
    bool b = false;
    CHECK(json_bool(json_get(v, "t"), &b) && b);
    CHECK(json_bool(json_get(v, "f"), &b) && !b);
    CHECK(json_is_null(json_get(v, "z")));

    TCASE("json: ausente, null y 0 son cosas distintas");
    const JsonVal *v2 = parse(&a, "{\"a\":0,\"b\":null}");
    CHECK(json_num(json_get(v2, "a"), &d) && d == 0.0);   /* 0 real */
    CHECK(!json_num(json_get(v2, "b"), &d));              /* null: no es número */
    CHECK(json_get(v2, "c") == NULL);                     /* ausente */
    CHECK(json_is_null(json_get(v2, "b")));
    CHECK(json_is_null(json_get(v2, "c")));               /* ausente cuenta como null */

    TCASE("json: arrays y anidamiento");
    const JsonVal *v3 = parse(&a, "{\"a\":[1,2,{\"b\":[3,[4,5]]}]}");
    CHECK_EQ_I(json_len(json_get(v3, "a")), 3);
    CHECK(json_num(json_path(v3, "a.0"), &d) && d == 1.0);
    CHECK(json_num(json_path(v3, "a.2.b.1.0"), &d) && d == 4.0);
    CHECK(json_path(v3, "a.9") == NULL);
    CHECK(json_path(v3, "a.2.nope") == NULL);
    CHECK(json_path(v3, "no.existe.nada") == NULL);

    TCASE("json: vacíos");
    CHECK(json_len(parse(&a, "[]")) == 0);
    CHECK(json_len(parse(&a, "{}")) == 0);
    CHECK(parse(&a, "[]") != NULL);

    TCASE("json: espacios en blanco por todas partes");
    const JsonVal *v4 = parse(&a, "  {\n\t\"a\" : [ 1 , 2 ] ,\r\n \"b\" : \"x\" }  ");
    CHECK(v4 != NULL);
    CHECK_EQ_I(json_len(json_get(v4, "a")), 2);

    TCASE("json: accesores son seguros con tipos equivocados");
    CHECK(json_get(json_get(v, "n"), "loquesea") == NULL);   /* get sobre número */
    CHECK(json_at(json_get(v, "s"), 0) == NULL);             /* at sobre cadena */
    CHECK(json_str(json_get(v, "n")) == NULL);               /* str sobre número */
    CHECK(!json_num(json_get(v, "s"), &d));                  /* num sobre cadena */
    CHECK(json_get(NULL, "x") == NULL);
    CHECK(json_len(NULL) == 0);

    arena_free(&a);
}

static void test_json_strings(void)
{
    Arena a;
    CHECK(arena_init(&a, 1u << 20, "test") == OK);

    TCASE("json: escapes");
    const JsonVal *v = parse(&a, "{\"s\":\"a\\\"b\\\\c\\nd\\te\\/f\"}");
    CHECK_EQ_S(json_str(json_get(v, "s")), "a\"b\\c\nd\te/f");

    TCASE("json: \\u a UTF-8");
    const JsonVal *v2 = parse(&a, "{\"s\":\"\\u0041\\u00e9\\u20ac\"}");
    CHECK_EQ_S(json_str(json_get(v2, "s")), "A\xc3\xa9\xe2\x82\xac");   /* A é € */

    TCASE("json: pares suplentes (emoji)");
    const JsonVal *v3 = parse(&a, "{\"s\":\"\\ud83d\\ude00\"}");
    CHECK_EQ_S(json_str(json_get(v3, "s")), "\xf0\x9f\x98\x80");        /* U+1F600 */

    TCASE("json: cadena vacía");
    const JsonVal *v4 = parse(&a, "{\"s\":\"\"}");
    CHECK_EQ_S(json_str(json_get(v4, "s")), "");

    arena_free(&a);
}

static void test_json_errors(void)
{
    Arena a;
    CHECK(arena_init(&a, 1u << 20, "test") == OK);

    TCASE("json: entradas inválidas fallan sin reventar");
    const char *bad[] = {
        "{",  "}", "[", "[1,2", "{\"a\":}", "{\"a\" 1}", "{a:1}",
        "{\"a\":1,}", "[1,]", "tru", "nul", "\"sin cerrar",
        "{\"a\":1} basura", "", "  ", "{\"a\":\"\\q\"}", "{\"a\":\"\\u12\"}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char *buf = arena_strdup(&a, bad[i]);
        const JsonVal *root = NULL;
        CHECK(json_parse(&a, buf, strlen(buf), &root) != OK);
    }

    TCASE("json: profundidad excesiva se corta (no desborda la pila)");
    size_t deep = JSON_MAX_DEPTH + 50;
    char *buf = (char *)malloc(deep * 2 + 2);
    CHECK(buf != NULL);
    for (size_t i = 0; i < deep; i++) buf[i] = '[';
    for (size_t i = 0; i < deep; i++) buf[deep + i] = ']';
    buf[deep * 2] = '\0';
    const JsonVal *root = NULL;
    CHECK(json_parse(&a, buf, deep * 2, &root) != OK);
    free(buf);

    arena_free(&a);
}

/* Respuesta reducida de Yahoo, con la estructura real verificada contra la API.
 * Incluye a propósito: nulls en medio de la serie y una sesión en curso. */
static const char *k_yahoo =
"{\"chart\":{\"result\":[{"
"\"meta\":{\"currency\":\"USD\",\"symbol\":\"AAPL\",\"exchangeName\":\"NMS\","
"\"gmtoffset\":-14400,\"timezone\":\"EDT\"},"
"\"timestamp\":[1704207600,1704294000,1704380400,1704639600],"
"\"indicators\":{"
"\"quote\":[{\"open\":[187.15,184.22,null,182.0],"
"\"high\":[188.44,185.88,null,183.0],"
"\"low\":[183.89,183.43,null,181.0],"
"\"close\":[185.64,184.25,null,182.5],"
"\"volume\":[82488700,58414500,null,40000000]}],"
"\"adjclose\":[{\"adjclose\":[184.23,182.85,null,181.1]}]"
"}}],\"error\":null}}";

static void test_yahoo_parse(void)
{
    Arena a;
    CHECK(arena_init(&a, 4u << 20, "test") == OK);

    TCASE("yahoo: timestamps -> fecha de MERCADO, no UTC");
    /* 1704207600 = 2024-01-02 14:30 UTC = 09:30 en Nueva York (gmtoffset -14400).
     * Si se ignorara el offset, varias sesiones caerían en el día equivocado. */
    char *buf = arena_strdup(&a, k_yahoo);
    Bar *bars = NULL;
    size_t n = 0;
    YahooResult meta;
    memset(&meta, 0, sizeof meta);
    CHECK(yahoo_parse_chart(&a, buf, strlen(buf), DATE_INVALID, &bars, &n, &meta) == OK);
    CHECK_EQ_I(n, 3);                                  /* la fila de nulls se cae */
    CHECK_EQ_I(bars[0].d, date_from_ymd(2024, 1, 2));
    CHECK_EQ_I(bars[1].d, date_from_ymd(2024, 1, 3));
    CHECK_EQ_I(bars[2].d, date_from_ymd(2024, 1, 7));

    TCASE("yahoo: valores y adjclose");
    CHECK_NEAR(bars[0].close, 185.64, 1e-9);
    CHECK_NEAR(bars[0].open, 187.15, 1e-9);
    CHECK_NEAR(bars[0].adj_close, 184.23, 1e-9);
    CHECK_EQ_I(bars[0].volume, 82488700);
    CHECK_EQ_I(meta.rows_null, 1);
    CHECK_EQ_S(meta.currency, "USD");

    TCASE("yahoo: descarta la sesión en curso");
    buf = arena_strdup(&a, k_yahoo);
    CHECK(yahoo_parse_chart(&a, buf, strlen(buf), date_from_ymd(2024, 1, 7),
                            &bars, &n, &meta) == OK);
    CHECK_EQ_I(n, 2);                                  /* la del 7 era la sesión de hoy */
    CHECK(meta.dropped_partial);

    TCASE("yahoo: error dentro de un 200");
    char *e1 = arena_strdup(&a,
        "{\"chart\":{\"result\":null,\"error\":{\"code\":\"Not Found\","
        "\"description\":\"No data found, symbol may be delisted\"}}}");
    CHECK(yahoo_parse_chart(&a, e1, strlen(e1), DATE_INVALID, &bars, &n, &meta) != OK);
    CHECK(strstr(err_msg(), "delisted") != NULL);

    TCASE("yahoo: respuestas incompletas no cuelan");
    const char *bad[] = {
        "{\"chart\":{\"result\":[]}}",
        "{\"chart\":{\"result\":[{\"meta\":{}}]}}",
        "{\"chart\":{\"result\":[{\"meta\":{},\"timestamp\":[],"
          "\"indicators\":{\"quote\":[{\"close\":[]}]}}]}}",
        "{}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char *b = arena_strdup(&a, bad[i]);
        CHECK(yahoo_parse_chart(&a, b, strlen(b), DATE_INVALID, &bars, &n, &meta) != OK);
    }

    arena_free(&a);
}

int main(void)
{
    puts("test_json");
    test_json_basics();
    test_json_strings();
    test_json_errors();
    test_yahoo_parse();
    return TEST_REPORT();
}
