autosar_add_unit_test(NAME test_os
                      SOURCES test_os.c ${AUTOSAR_ROOT}/platform/sim/Os_Port_Sim.c
                      MODULES Os SchM
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
