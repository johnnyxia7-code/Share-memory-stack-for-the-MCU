/**
 * @file    utest_stubs.h
 * @brief   Helpers exported by the stub sources in tests/framework.
 */
#ifndef UTEST_STUBS_H
#define UTEST_STUBS_H

/* tests/framework/SchM_Stub.c (linked unless the test uses the real SchM):
 * current critical-section nesting depth and number of unbalanced exits.     */
int utest_schm_depth(void);
int utest_schm_underflows(void);

#endif /* UTEST_STUBS_H */
