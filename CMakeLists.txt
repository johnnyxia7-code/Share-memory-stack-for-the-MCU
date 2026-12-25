cmake_minimum_required(VERSION 3.16)
project(ShM VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SHM_COVERAGE "Instrument the stack for gcov" OFF)
option(SHM_SANITIZE "Build with ASan + UBSan" OFF)

# Before the first target: the options of a directory reach only the targets
# that are created after them, and the stack itself must be instrumented.
if(SHM_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -g)
    add_link_options(-fsanitize=address,undefined)
endif()

set(SHM_WARNINGS
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow
    -Wcast-qual -Wcast-align -Wstrict-prototypes -Wmissing-prototypes
    -Wundef -Wswitch-default -Wformat=2 -Wnull-dereference -Wdouble-promotion)

# --- the stack (target independent, ASIL D units) ---------------------------
add_library(shm STATIC
    src/ShM.c
    src/ShM_Chan.c
    src/ShM_Proto.c
    src/ShM_CfgChk.c
    src/ShM_Crc.c)
target_include_directories(shm PUBLIC include PRIVATE src)
target_compile_options(shm PRIVATE ${SHM_WARNINGS})

# --- host simulation port and example configuration -------------------------
add_library(shm_port_posix STATIC
    port/posix/ShM_Port_Posix.c
    port/posix/ShM_Cmac.c)
target_include_directories(shm_port_posix PUBLIC include port/posix)
target_compile_options(shm_port_posix PRIVATE ${SHM_WARNINGS})

add_library(shm_cfg_example STATIC config/example/ShM_Lcfg.c)
target_include_directories(shm_cfg_example PUBLIC include config/example)
target_compile_options(shm_cfg_example PRIVATE ${SHM_WARNINGS})

# --- AURIX TC3xx / AUTOSAR Classic port and adapters -------------------------
# Built for the host against stub headers of Os, Csm, Fee and PduR and a
# simulation of the hardware accesses (tests/autosar_stubs).
set(SHM_AUTOSAR_INCLUDES
    include src port/tc3xx bsw config/example config/example_tc3xx
    tests/autosar_stubs port/posix)

add_library(shm_autosar OBJECT
    port/tc3xx/ShM_Port_Tc3xx.c
    port/tc3xx/ShM_Tc3xx_SafeState.c
    port/tc3xx/ShM_Tc3xx_Diag.c
    bsw/ShM_FvM.c
    bsw/ShM_PduR.c)
target_include_directories(shm_autosar PRIVATE ${SHM_AUTOSAR_INCLUDES})
target_compile_definitions(shm_autosar PRIVATE SHM_TC3XX_HOST_TEST)
target_compile_options(shm_autosar PRIVATE ${SHM_WARNINGS})

add_library(shm_cfg_tc3xx OBJECT
    config/example_tc3xx/ShM_Lcfg.c
    config/example_tc3xx/ShM_Tc3xx_Cbk.c
    config/example_tc3xx/ShM_PduR_Lcfg.c
    config/example_tc3xx/ShM_Integration.c)
target_include_directories(shm_cfg_tc3xx PRIVATE ${SHM_AUTOSAR_INCLUDES})
target_compile_definitions(shm_cfg_tc3xx PRIVATE SHM_TC3XX_HOST_TEST)
target_compile_options(shm_cfg_tc3xx PRIVATE ${SHM_WARNINGS})

add_library(autosar_stubs OBJECT
    tests/autosar_stubs/Stubs.c
    port/posix/ShM_Cmac.c)
target_include_directories(autosar_stubs PRIVATE ${SHM_AUTOSAR_INCLUDES})
target_compile_definitions(autosar_stubs PRIVATE SHM_TC3XX_HOST_TEST)
target_compile_options(autosar_stubs PRIVATE ${SHM_WARNINGS})

if(SHM_COVERAGE)
    target_compile_options(shm PRIVATE --coverage -O0 -g)
    target_compile_options(shm_autosar PRIVATE --coverage -O0 -g)
    add_link_options(--coverage)
endif()

# --- tests -------------------------------------------------------------------
enable_testing()
find_package(Threads REQUIRED)

add_executable(test_shm tests/test_shm.c)
target_include_directories(test_shm PRIVATE src tests)
target_link_libraries(test_shm PRIVATE shm shm_port_posix shm_cfg_example)
add_test(NAME unit_and_fault_injection COMMAND test_shm)

add_executable(test_stress tests/test_stress.c)
target_include_directories(test_stress PRIVATE src tests)
target_link_libraries(test_stress PRIVATE shm shm_port_posix shm_cfg_example Threads::Threads)
add_test(NAME concurrency_stress COMMAND test_stress)

# start-up with a configuration that violates a rule
add_executable(test_badcfg tests/test_badcfg.c)
target_include_directories(test_badcfg PRIVATE src tests)
target_link_libraries(test_badcfg PRIVATE shm shm_port_posix)
add_test(NAME invalid_configuration COMMAND test_badcfg)

# the stack at the upper limits of its configuration
add_executable(test_limits tests/test_limits.c)
target_include_directories(test_limits PRIVATE src tests)
target_link_libraries(test_limits PRIVATE shm shm_port_posix)
add_test(NAME configuration_limits COMMAND test_limits)

# TC3xx port, freshness value manager and PduR adapter against the mocks
add_executable(test_tc3xx tests/test_tc3xx.c
    tests/tc3xx_mpu_model.c
    config/example_tc3xx/ShM_Tc3xx_Lcfg.c
    $<TARGET_OBJECTS:shm_autosar>
    $<TARGET_OBJECTS:shm_cfg_tc3xx>
    $<TARGET_OBJECTS:autosar_stubs>)
target_include_directories(test_tc3xx PRIVATE ${SHM_AUTOSAR_INCLUDES} tests)
target_compile_definitions(test_tc3xx PRIVATE SHM_TC3XX_HOST_TEST)
target_link_libraries(test_tc3xx PRIVATE shm)
add_test(NAME tc3xx_autosar_port COMMAND test_tc3xx)

# the same tests with the other decision of the example on a start without an
# authentic copy of the history: no history in place of the lock
add_executable(test_tc3xx_failopen tests/test_tc3xx.c
    tests/tc3xx_mpu_model.c
    config/example_tc3xx/ShM_Tc3xx_Lcfg.c
    $<TARGET_OBJECTS:shm_autosar>
    $<TARGET_OBJECTS:shm_cfg_tc3xx>
    $<TARGET_OBJECTS:autosar_stubs>)
target_include_directories(test_tc3xx_failopen PRIVATE ${SHM_AUTOSAR_INCLUDES} tests)
target_compile_definitions(test_tc3xx_failopen PRIVATE SHM_TC3XX_HOST_TEST
    "SHM_TC3XX_NV_FAIL_CLOSED=(false)")
target_link_libraries(test_tc3xx_failopen PRIVATE shm)
add_test(NAME tc3xx_autosar_port_fail_open COMMAND test_tc3xx_failopen)

# the port with other configurations: no read isolation, optional items
# absent (variant 1), a partition that cannot be verified (variant 2), a start
# without an authentic copy of the history is locked (variant 3), the same
# without reset limit (variant 4), the same without NvM block (variant 5),
# the read of the history copy with too many repetitions (variant 6), with
# too long a wait before them (variant 7), with repetitions and no wait
# (variant 8)
foreach(variant IN ITEMS 1 2 3 4 5 6 7 8)
    add_executable(test_tc3xx_altcfg${variant} tests/test_tc3xx_altcfg.c
        tests/tc3xx_mpu_model.c
        $<TARGET_OBJECTS:shm_autosar>
        $<TARGET_OBJECTS:shm_cfg_tc3xx>
        $<TARGET_OBJECTS:autosar_stubs>)
    target_include_directories(test_tc3xx_altcfg${variant} PRIVATE ${SHM_AUTOSAR_INCLUDES} tests)
    target_compile_definitions(test_tc3xx_altcfg${variant} PRIVATE SHM_TC3XX_HOST_TEST)
    target_link_libraries(test_tc3xx_altcfg${variant} PRIVATE shm)
    add_test(NAME tc3xx_alternative_configuration_${variant} COMMAND test_tc3xx_altcfg${variant})
endforeach()
target_compile_definitions(test_tc3xx_altcfg2 PRIVATE ALTCFG_UNVERIFIABLE)
target_compile_definitions(test_tc3xx_altcfg3 PRIVATE ALTCFG_FAILCLOSED)
target_compile_definitions(test_tc3xx_altcfg4 PRIVATE ALTCFG_FAILCLOSED ALTCFG_NO_LIMIT)
target_compile_definitions(test_tc3xx_altcfg5 PRIVATE ALTCFG_FAILCLOSED ALTCFG_NO_NV)
target_compile_definitions(test_tc3xx_altcfg6 PRIVATE ALTCFG_FAILCLOSED ALTCFG_BAD_RETRIES)
target_compile_definitions(test_tc3xx_altcfg7 PRIVATE ALTCFG_FAILCLOSED ALTCFG_BAD_WAIT)
target_compile_definitions(test_tc3xx_altcfg8 PRIVATE ALTCFG_FAILCLOSED ALTCFG_NO_WAIT)
