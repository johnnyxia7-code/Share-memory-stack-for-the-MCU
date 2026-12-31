autosar_add_unit_test(NAME test_fls
                      SOURCES test_fls.c ${AUTOSAR_ROOT}/platform/sim/Fls_Hw_Sim.c
                      MODULES Det Fls
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
