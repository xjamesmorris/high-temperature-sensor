// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A minimal test harness: CHECK macros that report and carry on, and
// RUN_TEST() to run one test function. Results go to stderr, so tests can
// capture the firmware's stdout.

#ifndef TEST_H
#define TEST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int test_failures;
static int test_checks;
static const char *test_current;

#define CHECK(cond) do { \
    test_checks++; \
    if (!(cond)) { \
        test_failures++; \
        fprintf(stderr, "%s:%d: %s: CHECK(%s) failed\n", __FILE__, __LINE__, test_current, #cond); \
    } \
} while (0)

#define CHECK_INT(a, b) do { \
    long long check_a_ = (long long)(a), check_b_ = (long long)(b); \
    test_checks++; \
    if (check_a_ != check_b_) { \
        test_failures++; \
        fprintf(stderr, "%s:%d: %s: %s == %s failed: %lld != %lld\n", __FILE__, __LINE__, \
                test_current, #a, #b, check_a_, check_b_); \
    } \
} while (0)

#define CHECK_DOUBLE(a, b) do { \
    double check_a_ = (double)(a), check_b_ = (double)(b); \
    test_checks++; \
    if (check_a_ != check_b_) { \
        test_failures++; \
        fprintf(stderr, "%s:%d: %s: %s == %s failed: %g != %g\n", __FILE__, __LINE__, \
                test_current, #a, #b, check_a_, check_b_); \
    } \
} while (0)

#define CHECK_STR(a, b) do { \
    const char *check_a_ = (a), *check_b_ = (b); \
    test_checks++; \
    if (check_a_ == NULL || check_b_ == NULL || strcmp(check_a_, check_b_) != 0) { \
        test_failures++; \
        fprintf(stderr, "%s:%d: %s: %s == %s failed:\n  got:  \"%s\"\n  want: \"%s\"\n", \
                __FILE__, __LINE__, test_current, #a, #b, \
                check_a_ ? check_a_ : "(null)", check_b_ ? check_b_ : "(null)"); \
    } \
} while (0)

// Substring check, for looking through captured console output
#define CHECK_CONTAINS(hay, needle) do { \
    const char *check_h_ = (hay), *check_n_ = (needle); \
    test_checks++; \
    if (check_h_ == NULL || strstr(check_h_, check_n_) == NULL) { \
        test_failures++; \
        fprintf(stderr, "%s:%d: %s: expected to find \"%s\" in:\n%s\n", __FILE__, __LINE__, \
                test_current, check_n_, check_h_ ? check_h_ : "(null)"); \
    } \
} while (0)

#define CHECK_NOT_CONTAINS(hay, needle) do { \
    const char *check_h_ = (hay), *check_n_ = (needle); \
    test_checks++; \
    if (check_h_ != NULL && strstr(check_h_, check_n_) != NULL) { \
        test_failures++; \
        fprintf(stderr, "%s:%d: %s: did not expect \"%s\" in:\n%s\n", __FILE__, __LINE__, \
                test_current, check_n_, check_h_); \
    } \
} while (0)

// Set TEST_VERBOSE in the environment to see each test's name as it starts
#define RUN_TEST(fn) do { \
    test_current = #fn; \
    if (getenv("TEST_VERBOSE") != NULL) { \
        fprintf(stderr, "  %s\n", test_current); \
    } \
    test_setup(); \
    fn(); \
} while (0)

// Call at the end of main()
static inline int test_report(const char *suite) {
    if (test_failures) {
        fprintf(stderr, "%s: FAILED %d of %d checks\n", suite, test_failures, test_checks);
        return 1;
    }
    fprintf(stderr, "%s: all %d checks passed\n", suite, test_checks);
    return 0;
}

#endif
