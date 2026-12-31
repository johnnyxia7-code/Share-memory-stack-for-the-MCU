# The Fee is tested on top of the real flash driver and the simulated NOR
# device: its behaviour is defined by what ends up in the flash image.
autosar_add_unit_test(NAME test_fee
                      SOURCES test_fee.c ${AUTOSAR_ROOT}/platform/sim/Fls_Hw_Sim.c
                      MODULES Det Fls Fee
                      INCLUDES ${AUTOSAR_ROOT}/platform/sim)
