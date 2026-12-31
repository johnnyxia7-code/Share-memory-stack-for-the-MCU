autosar_add_unit_test(NAME test_someipxf SOURCES test_someipxf.c MODULES Det SomeIpXf)
autosar_add_unit_test(NAME test_comxf    SOURCES test_comxf.c    MODULES Det ComXf)
autosar_add_unit_test(NAME test_e2exf    SOURCES test_e2exf.c    MODULES Det Crc E2E E2EXf)
autosar_add_unit_test(NAME test_xfrm_chain SOURCES test_xfrm_chain.c
                      MODULES Det Crc E2E E2EXf SomeIpXf ComXf)
