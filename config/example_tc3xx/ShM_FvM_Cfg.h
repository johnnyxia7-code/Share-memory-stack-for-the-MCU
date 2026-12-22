/**
 * @file    ShM_FvM_Cfg.h
 * @brief   Example pre-compile configuration of the freshness value manager.
 */
#ifndef SHM_FVM_CFG_H
#define SHM_FVM_CFG_H

#include "Fee.h"
#include "Fls_17_Dmu.h"

/** The two Fee blocks of the trip counter, 16 bytes each, immediate data off.
 *  Configure them in different Fee / flash sectors where the Fee allows it. */
#define SHM_FVM_FEE_BLOCK_A     (FeeConf_FeeBlockConfiguration_ShM_FvM_A)
#define SHM_FVM_FEE_BLOCK_B     (FeeConf_FeeBlockConfiguration_ShM_FvM_B)

/** Upper bound of memory stack cycles per job before the job is cancelled.
 *  Derive it from the worst case write time of the data flash. */
#define SHM_FVM_MAX_POLL_CYCLES (20000U)

/** One processing step of the memory stack below Fee. */
#define SHM_FVM_MEMSTACK_MAINFUNCTION() \
    do { \
        Fee_MainFunction(); \
        Fls_17_Dmu_MainFunction(); \
    } while (0)

#endif /* SHM_FVM_CFG_H */
