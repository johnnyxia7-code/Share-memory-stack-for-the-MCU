autosar_add_unit_test(NAME test_bswm SOURCES test_bswm.c MODULES Det BswM)
autosar_add_unit_test(NAME test_ecum SOURCES test_ecum.c MODULES Det EcuM)
autosar_add_unit_test(NAME test_mcu
                      SOURCES test_mcu.c ${AUTOSAR_ROOT}/platform/sim/Mcu_Hw_Sim.c
                      MODULES Det Mcu
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
