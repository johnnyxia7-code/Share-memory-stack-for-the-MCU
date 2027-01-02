/* Unit test of the MCU driver on the simulated hardware. */
#include "Mcu.h"
#include "Mcu_Hw_Sim.h"
#include "Det.h"
#include "utest.h"

static const Mcu_ConfigType Config = { 2u, 2u };

static void test_mcu(void)
{
    Std_VersionInfoType v;

    Det_Init(NULL_PTR);
    McuSim_Reset();
    UT_CHECK_EQ(Mcu_GetResetReason(), MCU_RESET_UNDEFINED);     /* before init */
    Mcu_PerformReset();
    UT_CHECK_EQ(McuSim_GetResetRequests(), 0);
    Mcu_Init(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);

    McuSim_SetResetReason(MCU_WATCHDOG_RESET, 0x08u);
    Mcu_Init(&Config);
    UT_CHECK_EQ(Mcu_GetResetReason(), MCU_WATCHDOG_RESET);
    UT_CHECK_EQ(Mcu_GetResetRawValue(), 0x08);
    UT_CHECK_EQ(Mcu_InitClock(0u), E_OK);
    UT_CHECK_EQ(Mcu_InitClock(2u), E_NOT_OK);
    McuSim_SetPllLocked(FALSE);
    UT_CHECK_EQ(Mcu_GetPllStatus(), MCU_PLL_UNLOCKED);
    UT_CHECK_EQ(Mcu_DistributePllClock(), E_NOT_OK);
    McuSim_SetPllLocked(TRUE);
    UT_CHECK_EQ(Mcu_GetPllStatus(), MCU_PLL_LOCKED);
    UT_CHECK_EQ(Mcu_DistributePllClock(), E_OK);
    Mcu_SetMode(1u);
    UT_CHECK_EQ(McuSim_GetMode(), 1);
    Mcu_SetMode(5u);
    UT_CHECK_EQ(McuSim_GetMode(), 1);
    Mcu_PerformReset();
    UT_CHECK_EQ(McuSim_GetResetRequests(), 1);
    Mcu_GetVersionInfo(&v);
    UT_CHECK_EQ(v.moduleID, 101);
}

int main(void)
{
    UT_RUN(test_mcu);
    return UT_RESULT();
}
