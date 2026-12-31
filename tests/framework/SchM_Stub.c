/**
 * @file    SchM_Stub.c
 * @brief   Critical-section stub for unit tests that do not link SchM + Os.
 *
 * Tracks the nesting depth so that a test can assert balanced enter/exit
 * calls through utest_schm_depth().
 */
#include "SchM.h"
#include "utest_stubs.h"

static int SchM_StubDepth;
static int SchM_StubUnderflow;

void SchM_EnterCritical(void)
{
    SchM_StubDepth++;
}

void SchM_ExitCritical(void)
{
    if (SchM_StubDepth > 0) {
        SchM_StubDepth--;
    } else {
        SchM_StubUnderflow++;
    }
}

void SchM_Init(void) { }
void SchM_Start(void) { }
void SchM_Deinit(void) { }

int utest_schm_depth(void)
{
    return SchM_StubDepth;
}

int utest_schm_underflows(void)
{
    return SchM_StubUnderflow;
}
