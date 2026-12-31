autosar_add_unit_test(NAME test_can
                      SOURCES test_can.c ${AUTOSAR_ROOT}/platform/sim/Can_Hw_Sim.c
                      MODULES Det Can
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
