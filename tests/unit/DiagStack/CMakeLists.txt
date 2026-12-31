# Dcm + Dem + FiM together; PduR, ComM, BswM and NvM are stubs in the test source.
autosar_add_unit_test(NAME test_diag_stack SOURCES test_diag_stack.c MODULES Det Dem FiM Dcm)
