# NvM on its own: the MemIf (with a small block store), the BswM callbacks and
# the application callbacks are stubbed in the test source.
autosar_add_unit_test(NAME test_nvm
                      SOURCES test_nvm.c
                      MODULES Det Crc NvM)
