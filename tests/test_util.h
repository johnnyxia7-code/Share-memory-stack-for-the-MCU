/**
 * @file    test_util.h
 * @brief   Minimal test harness (no external dependency).
 */
#ifndef TEST_UTIL_H
#define TEST_UTIL_H

#include <stdio.h>
#include <stdint.h>

static unsigned g_checks;
static unsigned g_failures;
static const char *g_testName = "";

#define CHECK(cond) \
    do { \
        g_checks++; \
        if (!(cond)) { \
            g_failures++; \
            printf("  FAIL %s (%s:%d): %s\n", g_testName, __FILE__, __LINE__, #cond); \
        } \
    } while (0)

#define CHECK_EQ(actual, expected) \
    do { \
        const unsigned long long a_ = (unsigned long long)(actual); \
        const unsigned long long e_ = (unsigned long long)(expected); \
        g_checks++; \
        if (a_ != e_) { \
            g_failures++; \
            printf("  FAIL %s (%s:%d): %s = 0x%llX, expected %s = 0x%llX\n", g_testName, \
                   __FILE__, __LINE__, #actual, a_, #expected, e_); \
        } \
    } while (0)

/* id: test case id, reqs: verified requirements (traceability, docs/06) */
#define RUN(id, reqs, fn) \
    do { \
        const unsigned before_ = g_failures; \
        g_testName = id; \
        fn(); \
        printf("%-6s %-4s %-38s [%s]\n", id, (g_failures == before_) ? "PASS" : "FAIL", #fn, reqs); \
    } while (0)

#endif /* TEST_UTIL_H */
