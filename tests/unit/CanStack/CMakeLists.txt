autosar_add_unit_test(NAME test_canstack
                      SOURCES test_canstack.c ${AUTOSAR_ROOT}/platform/sim/Can_Hw_Sim.c
                      MODULES Det Can CanIf CanTp
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
