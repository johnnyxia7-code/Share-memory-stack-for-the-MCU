cmake_minimum_required(VERSION 3.16)
project(ShM VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SHM_COVERAGE "Instrument the stack for gcov" OFF)
option(SHM_SANITIZE "Build with ASan + UBSan" OFF)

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

if(SHM_COVERAGE)
    target_compile_options(shm PRIVATE --coverage -O0 -g)
    add_link_options(--coverage)
endif()

if(SHM_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -g)
    add_link_options(-fsanitize=address,undefined)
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
