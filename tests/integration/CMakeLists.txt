# Integration tests: the complete demo ECU on the simulation ports.
add_executable(test_demo_ecu test_demo_ecu.c)
target_link_libraries(test_demo_ecu PRIVATE demo_ecu_bsw)
target_include_directories(test_demo_ecu PRIVATE ${AUTOSAR_ROOT}/tests/framework)
autosar_set_warnings(test_demo_ecu)
add_test(NAME test_demo_ecu COMMAND test_demo_ecu)
