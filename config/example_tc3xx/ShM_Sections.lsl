// ShM_Sections.lsl
//
// Example linker script fragment (TASKING VX-toolset for TriCore) for the
// sections of ShM_MemMap.h. Not built or tested in this repository: adapt
// memory names, derivative and group syntax to the linker script of the
// project.
//
// Shared areas: non-cached view of the DLMU of CPU0 (0xB0000000). Never use
// the cached view (0x90000000) or the core local DSPR view (0xD0000000).
//
// Every group starts and ends on an 8 byte boundary, the granularity of the
// TC3xx data protection ranges, and contains nothing but its section. The
// OS configuration uses the group limits _lc_gb_<group> / _lc_ge_<group> as
// MPU range limits:
//
//   group                       OsApp_Safety  OsApp_Ctrl  OsApp_Com
//   shm_shared_safety_to_ctrl_com    RW           RO          RO
//   shm_shared_safety_to_com         RW           --          RO
//   shm_shared_ctrl_to_safety        RO           RW          --
//   shm_shared_com_to_safety         RO           --          RW
//   shm_private_<partition>          RW for the partition, nobody else
//   shm_privileged                   no access for non-trusted applications

// The sections *_noinit hold the history and the requests of the ECU reaction
// (ShM_Tc3xx_SafeState.h). They are compiled with "#pragma noclear": the
// start-up code must not initialise them, so that they keep their content
// over a warm reset. They lie in the group of their owner and are covered by
// the same MPU range.

section_layout :vtc:linear
{
    group shm_shared (ordered, contiguous, run_addr = mem:cpu0_dlmu/not_cached)
    {
        group shm_shared_safety_to_ctrl_com (ordered, align = 8)
        {
            select "(.bss|.data).shm_shared_safety_to_ctrl_com";
        }
        group shm_shared_safety_to_com (ordered, align = 8)
        {
            select "(.bss|.data).shm_shared_safety_to_com";
        }
        group shm_shared_ctrl_to_safety (ordered, align = 8)
        {
            select "(.bss|.data).shm_shared_ctrl_to_safety";
        }
        group shm_shared_com_to_safety (ordered, align = 8)
        {
            select "(.bss|.data).shm_shared_com_to_safety";
        }
    }

    group shm_private_safety (ordered, align = 8, run_addr = mem:dsram0)
    {
        select "(.bss|.data).shm_private_safety";
        select ".bss.shm_private_safety_noinit";
    }
    group shm_private_ctrl (ordered, align = 8, run_addr = mem:dsram1)
    {
        select "(.bss|.data).shm_private_ctrl";
        select ".bss.shm_private_ctrl_noinit";
    }
    group shm_private_com (ordered, align = 8, run_addr = mem:dsram2)
    {
        select "(.bss|.data).shm_private_com";
        select ".bss.shm_private_com_noinit";
    }
    group shm_privileged (ordered, align = 8, run_addr = mem:dsram0)
    {
        select "(.bss|.data).shm_privileged";
        select ".bss.shm_privileged_noinit";
    }
}
