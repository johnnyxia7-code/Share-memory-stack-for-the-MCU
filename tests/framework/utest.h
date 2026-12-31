/**
 * @file    utest.h
 * @brief   Minimal header-only unit test framework for the host tests.
 *
 *   static void test_something(void) { UT_CHECK_EQ(1 + 1, 2); }
 *
 *   int main(void) {
 *       UT_RUN(test_something);
 *       return UT_RESULT();
 *   }
 *
 * UT_CHECK* record a failure and continue, UT_REQUIRE* return from the test
 * function on failure.  Every test executable returns non-zero if any check
 * failed, which is what CTest evaluates.
 */
#ifndef UTEST_H
#define UTEST_H

#include <stdio.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define UT_UNUSED __attribute__((unused))
#else
#define UT_UNUSED
#endif

/* The counters are per translation unit: keep all tests of one executable in
 * the source file that contains main().                                      */
static int ut_failures UT_UNUSED;
static int ut_checks UT_UNUSED;
static int ut_tests UT_UNUSED;
static int ut_tests_failed UT_UNUSED;

UT_UNUSED static inline void ut_report(const char* file, int line, const char* text)
{
    ut_failures++;
    printf("    FAIL %s:%d: %s\n", file, line, text);
}

UT_UNUSED static inline void ut_report_eq(const char* file, int line, const char* a_text, const char* b_text,
                                long long a, long long b)
{
    ut_failures++;
    printf("    FAIL %s:%d: %s == %s (got %lld / 0x%llX, expected %lld / 0x%llX)\n",
           file, line, a_text, b_text, a, (unsigned long long)a, b, (unsigned long long)b);
}

UT_UNUSED static inline void ut_report_mem(const char* file, int line, const char* a_text, const char* b_text,
                                 const void* a, const void* b, size_t n)
{
    const unsigned char* pa = (const unsigned char*)a;
    const unsigned char* pb = (const unsigned char*)b;
    size_t i;

    ut_failures++;
    printf("    FAIL %s:%d: memory %s == %s (%u bytes)\n      got     :", file, line, a_text, b_text,
           (unsigned)n);
    for (i = 0; i < n; i++) { printf(" %02X", pa[i]); }
    printf("\n      expected:");
    for (i = 0; i < n; i++) { printf(" %02X", pb[i]); }
    printf("\n");
}

#define UT_CHECK(cond) \
    do { ut_checks++; if (!(cond)) { ut_report(__FILE__, __LINE__, #cond); } } while (0)

#define UT_CHECK_EQ(a, b) \
    do { long long ut_a_ = (long long)(a); long long ut_b_ = (long long)(b); ut_checks++; \
         if (ut_a_ != ut_b_) { ut_report_eq(__FILE__, __LINE__, #a, #b, ut_a_, ut_b_); } } while (0)

#define UT_CHECK_MEM(a, b, n) \
    do { ut_checks++; if (memcmp((a), (b), (n)) != 0) { \
         ut_report_mem(__FILE__, __LINE__, #a, #b, (a), (b), (n)); } } while (0)

#define UT_REQUIRE(cond) \
    do { ut_checks++; if (!(cond)) { ut_report(__FILE__, __LINE__, #cond); return; } } while (0)

#define UT_REQUIRE_EQ(a, b) \
    do { long long ut_a_ = (long long)(a); long long ut_b_ = (long long)(b); ut_checks++; \
         if (ut_a_ != ut_b_) { ut_report_eq(__FILE__, __LINE__, #a, #b, ut_a_, ut_b_); return; } } while (0)

#define UT_RUN(fn) \
    do { int ut_before_ = ut_failures; ut_tests++; fn(); \
         if (ut_failures != ut_before_) { ut_tests_failed++; } \
         printf("[%s] %s\n", (ut_failures == ut_before_) ? " OK " : "FAIL", #fn); } while (0)

#define UT_RESULT() \
    (printf("%d tests, %d failed, %d checks, %d failed checks\n", ut_tests, ut_tests_failed, \
            ut_checks, ut_failures), (ut_failures == 0) ? 0 : 1)

#include "utest_stubs.h"

#endif /* UTEST_H */
