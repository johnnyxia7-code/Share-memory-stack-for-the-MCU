/**
 * @file    ShM_MemMap.h
 * @brief   Example memory mapping of the Shared Memory Manager for the
 *          TASKING VX-toolset for TriCore. Adapt the pragmas to the compiler
 *          and to the memory mapping concept of the project.
 *
 * Each keyword selects one linker section. The linker script places every
 * section into its own MPU region (config/example_tc3xx/ShM_Sections.lsl):
 *
 *   SHARED_<owner>_TO_<readers>   shared areas, one section per combination
 *                                 of owner and readers
 *   PRIVATE_<partition>           endpoint contexts, state, event latch and
 *                                 PduR adapter data of one partition
 *   PRIVILEGED                    data only supervisor mode code may write
 *
 * The file is included several times and has no include guard on purpose.
 */
#if defined(SHM_START_SEC_SHARED_SAFETY_TO_CTRL_COM)
#undef SHM_START_SEC_SHARED_SAFETY_TO_CTRL_COM
#if defined(__TASKING__)
#pragma section all "shm_shared_safety_to_ctrl_com"
#endif
#elif defined(SHM_START_SEC_SHARED_SAFETY_TO_COM)
#undef SHM_START_SEC_SHARED_SAFETY_TO_COM
#if defined(__TASKING__)
#pragma section all "shm_shared_safety_to_com"
#endif
#elif defined(SHM_START_SEC_SHARED_CTRL_TO_SAFETY)
#undef SHM_START_SEC_SHARED_CTRL_TO_SAFETY
#if defined(__TASKING__)
#pragma section all "shm_shared_ctrl_to_safety"
#endif
#elif defined(SHM_START_SEC_SHARED_COM_TO_SAFETY)
#undef SHM_START_SEC_SHARED_COM_TO_SAFETY
#if defined(__TASKING__)
#pragma section all "shm_shared_com_to_safety"
#endif
#elif defined(SHM_START_SEC_PRIVATE_SAFETY)
#undef SHM_START_SEC_PRIVATE_SAFETY
#if defined(__TASKING__)
#pragma section all "shm_private_safety"
#endif
#elif defined(SHM_START_SEC_PRIVATE_CTRL)
#undef SHM_START_SEC_PRIVATE_CTRL
#if defined(__TASKING__)
#pragma section all "shm_private_ctrl"
#endif
#elif defined(SHM_START_SEC_PRIVATE_COM)
#undef SHM_START_SEC_PRIVATE_COM
#if defined(__TASKING__)
#pragma section all "shm_private_com"
#endif
#elif defined(SHM_START_SEC_PRIVILEGED)
#undef SHM_START_SEC_PRIVILEGED
#if defined(__TASKING__)
#pragma section all "shm_privileged"
#endif
/* Sections the start-up code does not initialise: they keep their content
 * over a warm reset (history and requests of the ECU reaction). */
#elif defined(SHM_START_SEC_PRIVATE_SAFETY_NOINIT)
#undef SHM_START_SEC_PRIVATE_SAFETY_NOINIT
#if defined(__TASKING__)
#pragma section all "shm_private_safety_noinit"
#pragma noclear
#endif
#elif defined(SHM_START_SEC_PRIVATE_CTRL_NOINIT)
#undef SHM_START_SEC_PRIVATE_CTRL_NOINIT
#if defined(__TASKING__)
#pragma section all "shm_private_ctrl_noinit"
#pragma noclear
#endif
#elif defined(SHM_START_SEC_PRIVATE_COM_NOINIT)
#undef SHM_START_SEC_PRIVATE_COM_NOINIT
#if defined(__TASKING__)
#pragma section all "shm_private_com_noinit"
#pragma noclear
#endif
#elif defined(SHM_START_SEC_PRIVILEGED_NOINIT)
#undef SHM_START_SEC_PRIVILEGED_NOINIT
#if defined(__TASKING__)
#pragma section all "shm_privileged_noinit"
#pragma noclear
#endif
#elif defined(SHM_FVM_START_SEC_VAR_INIT_32)
#undef SHM_FVM_START_SEC_VAR_INIT_32
#if defined(__TASKING__)
#pragma section all "shm_privileged"
#endif
#elif defined(SHM_STOP_SEC)
#undef SHM_STOP_SEC
#if defined(__TASKING__)
#pragma section all restore
#pragma clear
#endif
#elif defined(SHM_FVM_STOP_SEC_VAR_INIT_32)
#undef SHM_FVM_STOP_SEC_VAR_INIT_32
#if defined(__TASKING__)
#pragma section all restore
#endif
#else
#error "ShM_MemMap.h: unknown memory section"
#endif
