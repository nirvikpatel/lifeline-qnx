/* Minimal unit-test harness. Each test program prints "ok"/"FAIL" per test and ends with
 *   lf_test: <program> <checks> checks <failures> failures
 * which tools/test.py parses. Exit status is 0 only if there were no failures. */
#ifndef LF_TEST_H
#define LF_TEST_H

#include <math.h>
#include <stdio.h>
#include <string.h>

static int lf_test_checks;
static int lf_test_failures;

#define CHECK(c)                                                                                \
    do {                                                                                        \
        lf_test_checks++;                                                                       \
        if (!(c)) {                                                                             \
            lf_test_failures++;                                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                       \
        }                                                                                       \
    } while (0)

#define CHECK_INT(a, b)                                                                         \
    do {                                                                                        \
        long long lf_a_ = (long long)(a), lf_b_ = (long long)(b);                               \
        lf_test_checks++;                                                                       \
        if (lf_a_ != lf_b_) {                                                                   \
            lf_test_failures++;                                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, \
                    lf_a_, lf_b_);                                                              \
        }                                                                                       \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                   \
    do {                                                                                        \
        double lf_a_ = (double)(a), lf_b_ = (double)(b);                                        \
        lf_test_checks++;                                                                       \
        if (!(fabs(lf_a_ - lf_b_) <= (tol))) {                                                  \
            lf_test_failures++;                                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s ~= %s (%g vs %g, tol %g)\n", __FILE__, __LINE__, #a, \
                    #b, lf_a_, lf_b_, (double)(tol));                                           \
        }                                                                                       \
    } while (0)

#define CHECK_STR_HAS(s, sub)                                                                   \
    do {                                                                                        \
        lf_test_checks++;                                                                       \
        if (!strstr((s), (sub))) {                                                              \
            lf_test_failures++;                                                                 \
            fprintf(stderr, "  FAIL %s:%d: '%s' does not contain '%s'\n", __FILE__, __LINE__, (s), \
                    (sub));                                                                     \
        }                                                                                       \
    } while (0)

#define RUN(test)                                                                               \
    do {                                                                                        \
        int lf_f0_ = lf_test_failures;                                                          \
        test();                                                                                 \
        printf("%s %s\n", lf_test_failures == lf_f0_ ? "ok  " : "FAIL", #test);                  \
        fflush(stdout);                                                                         \
    } while (0)

#define TEST_DONE(name)                                                                         \
    do {                                                                                        \
        printf("lf_test: %s %d checks %d failures\n", (name), lf_test_checks, lf_test_failures); \
        return lf_test_failures ? 1 : 0;                                                        \
    } while (0)

#endif
