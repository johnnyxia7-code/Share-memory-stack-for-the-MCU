autosar_add_unit_test(NAME test_nmstack
                      SOURCES test_nmstack.c NmStack_PBcfg.c
                      MODULES Det ComM CanSM Nm CanNm)
