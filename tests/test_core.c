/* Tests de core/: arena, fechas, vec. Valores de referencia calculados a mano. */
#include "test_util.h"

#include "../src/core/date.h"
#include "../src/core/mem.h"
#include "../src/core/vec.h"

static void test_arena(void)
{
    TCASE("arena: reserva, alineación y marcas");
    Arena a;
    CHECK(arena_init(&a, 4096, "test") == OK);

    char *p1 = (char *)arena_alloc(&a, 10, 1);
    CHECK(p1 != NULL);
    for (int i = 0; i < 10; i++) CHECK_EQ_I(p1[i], 0);   /* memoria a cero */

    double *p2 = ARENA_NEW(&a, double);
    CHECK(p2 != NULL);
    CHECK_EQ_I((size_t)p2 % _Alignof(double), 0);

    size_t m = arena_mark(&a);
    void *p3 = arena_alloc(&a, 1000, 16);
    CHECK(p3 != NULL);
    CHECK(a.used > m);
    arena_release(&a, m);
    CHECK_EQ_I(a.used, m);

    TCASE("arena: agotamiento devuelve NULL, no revienta");
    CHECK(arena_alloc(&a, 1u << 20, 16) == NULL);
    CHECK(a.used == m);                      /* no consumió nada al fallar */

    TCASE("arena: strdup y sprintf");
    CHECK_EQ_S(arena_strdup(&a, "hola"), "hola");
    CHECK_EQ_S(arena_sprintf(&a, "%s-%d", "ab", 42), "ab-42");

    CHECK(a.high_water >= a.used);
    arena_free(&a);
    CHECK(a.base == NULL);
}

static void test_date_roundtrip(void)
{
    TCASE("date: ida y vuelta ymd <-> juliano");
    struct { int y, m, d; } cases[] = {
        {1970,1,1}, {2000,2,29}, {1999,12,31}, {2024,2,29}, {2026,9,17}, {1900,3,1}
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        Date jd = date_from_ymd(cases[i].y, cases[i].m, cases[i].d);
        CHECK(jd != DATE_INVALID);
        int y, m, d;
        date_to_ymd(jd, &y, &m, &d);
        CHECK_EQ_I(y, cases[i].y);
        CHECK_EQ_I(m, cases[i].m);
        CHECK_EQ_I(d, cases[i].d);
    }

    TCASE("date: valores conocidos");
    CHECK_EQ_I(date_from_ymd(1970, 1, 1), 2440588);      /* referencia estándar */
    CHECK_EQ_I(date_from_ymd(2000, 1, 1), 2451545);

    TCASE("date: años bisiestos");
    CHECK(date_is_valid_ymd(2000, 2, 29));               /* divisible por 400 */
    CHECK(!date_is_valid_ymd(1900, 2, 29));              /* divisible por 100 */
    CHECK(date_is_valid_ymd(2024, 2, 29));
    CHECK(!date_is_valid_ymd(2023, 2, 29));
    CHECK(!date_is_valid_ymd(2023, 13, 1));
    CHECK(!date_is_valid_ymd(2023, 4, 31));

    TCASE("date: diferencias");
    CHECK_EQ_I(date_diff_days(date_from_ymd(2024,3,1), date_from_ymd(2024,2,28)), 2);
    CHECK_EQ_I(date_diff_days(date_from_ymd(2023,3,1), date_from_ymd(2023,2,28)), 1);
    CHECK_EQ_I(date_diff_days(date_from_ymd(2001,1,1), date_from_ymd(2000,1,1)), 366);
}

static void test_date_parse_format(void)
{
    TCASE("date: parse");
    Date d = 0;
    CHECK(date_parse("2026-09-17", &d) == OK);
    CHECK_EQ_I(d, date_from_ymd(2026, 9, 17));
    CHECK(date_parse("2026/09/17", &d) == OK);
    CHECK_EQ_I(d, date_from_ymd(2026, 9, 17));

    CHECK(date_parse("2026-13-01", &d) != OK);
    CHECK(date_parse("no es fecha", &d) != OK);
    CHECK(date_parse("2026-09/17", &d) != OK);
    CHECK(date_parse("", &d) != OK);

    TCASE("date: format");
    char buf[12];
    CHECK_EQ_S(date_format(date_from_ymd(2026, 1, 5), buf, sizeof buf), "2026-01-05");

    TCASE("date: día de la semana");
    /* 1970-01-01 fue jueves; 2026-09-17 es jueves. 0=lunes. */
    CHECK_EQ_I(date_weekday(date_from_ymd(1970, 1, 1)), 3);
    CHECK_EQ_I(date_weekday(date_from_ymd(2026, 9, 17)), 3);
    CHECK(date_is_weekend(date_from_ymd(2026, 9, 19)));   /* sábado */
    CHECK(date_is_weekend(date_from_ymd(2026, 9, 20)));   /* domingo */
    CHECK(!date_is_weekend(date_from_ymd(2026, 9, 18)));  /* viernes */

    TCASE("date: add_months conserva fin de mes");
    char b2[12];
    CHECK_EQ_S(date_format(date_add_months(date_from_ymd(2024,1,31), 1), b2, sizeof b2),
               "2024-02-29");
    CHECK_EQ_S(date_format(date_add_months(date_from_ymd(2023,1,31), 1), b2, sizeof b2),
               "2023-02-28");
    CHECK_EQ_S(date_format(date_add_months(date_from_ymd(2024,12,15), 1), b2, sizeof b2),
               "2025-01-15");
    CHECK_EQ_S(date_format(date_add_months(date_from_ymd(2024,3,15), -3), b2, sizeof b2),
               "2023-12-15");
}

static void test_vec(void)
{
    TCASE("vec: crecimiento");
    VEC(int) v;
    vec_init(&v);
    for (int i = 0; i < 1000; i++) CHECK(vec_push(&v, i));
    CHECK_EQ_I(v.len, 1000);
    CHECK_EQ_I(vec_at(&v, 0), 0);
    CHECK_EQ_I(vec_at(&v, 999), 999);
    CHECK_EQ_I(vec_last(&v), 999);
    vec_clear(&v);
    CHECK_EQ_I(v.len, 0);
    CHECK(v.cap >= 1000);          /* clear no libera */
    vec_free(&v);
    CHECK(v.data == NULL);
}

int main(void)
{
    puts("test_core");
    test_arena();
    test_date_roundtrip();
    test_date_parse_format();
    test_vec();
    return TEST_REPORT();
}
