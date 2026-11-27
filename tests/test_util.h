/* test_util.h — micro-framework de asserts. Sin dependencias. */
#ifndef INVEST_TEST_UTIL_H
#define INVEST_TEST_UTIL_H

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_tests = 0, g_fails = 0;
static const char *g_case = "";

#define TCASE(name) (g_case = (name), printf("  %s\n", (name)))

#define CHECK(cond) do {                                                      \
    g_tests++;                                                                \
    if (!(cond)) {                                                            \
        g_fails++;                                                            \
        printf("    FALLO %s:%d [%s] %s\n", __FILE__, __LINE__, g_case, #cond); \
    }                                                                         \
} while (0)

#define CHECK_EQ_I(a, b) do {                                                 \
    long long a_ = (long long)(a), b_ = (long long)(b);                       \
    g_tests++;                                                                \
    if (a_ != b_) {                                                           \
        g_fails++;                                                            \
        printf("    FALLO %s:%d [%s] %s == %s  (%lld vs %lld)\n",             \
               __FILE__, __LINE__, g_case, #a, #b, a_, b_);                   \
    }                                                                         \
} while (0)

#define CHECK_EQ_S(a, b) do {                                                 \
    const char *a_ = (a), *b_ = (b);                                          \
    g_tests++;                                                                \
    if (!a_ || !b_ || strcmp(a_, b_) != 0) {                                  \
        g_fails++;                                                            \
        printf("    FALLO %s:%d [%s] '%s' != '%s'\n",                         \
               __FILE__, __LINE__, g_case, a_ ? a_ : "(null)", b_ ? b_ : "(null)"); \
    }                                                                         \
} while (0)

#define CHECK_NEAR(a, b, eps) do {                                            \
    double a_ = (a), b_ = (b);                                                \
    g_tests++;                                                                \
    if (!(fabs(a_ - b_) <= (eps))) {                                          \
        g_fails++;                                                            \
        printf("    FALLO %s:%d [%s] %.10g ~= %.10g (eps %g)\n",              \
               __FILE__, __LINE__, g_case, a_, b_, (double)(eps));            \
    }                                                                         \
} while (0)

#define TEST_REPORT() (printf("\n%d comprobaciones, %d fallos\n", g_tests, g_fails), \
                       g_fails == 0 ? 0 : 1)

#endif
