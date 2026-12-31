# End-to-end test of the memory stack: NvM -> MemIf -> Fee -> Fls -> simulated
# NOR flash.  The *_Cfg.h / *_PBcfg.c / *_Lcfg.c files in this directory are a
# complete example configuration of the four modules.
autosar_add_unit_test(NAME test_memstack
                      SOURCES test_memstack.c Fls_PBcfg.c Fee_PBcfg.c MemIf_Lcfg.c NvM_PBcfg.c
                              ${AUTOSAR_ROOT}/platform/sim/Fls_Hw_Sim.c
                      MODULES Det Crc Fls Fee MemIf NvM
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
