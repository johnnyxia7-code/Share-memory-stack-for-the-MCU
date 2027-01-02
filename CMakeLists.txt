cmake_minimum_required(VERSION 3.16)
project(AutosarCpStack VERSION 1.0.0 LANGUAGES C)

option(AUTOSAR_BUILD_TESTS    "Build unit and integration tests (host only)" ON)
option(AUTOSAR_BUILD_EXAMPLES "Build the demo ECU and its integration tests"  ON)
option(AUTOSAR_WERROR         "Treat compiler warnings as errors"            ON)
option(AUTOSAR_SANITIZE       "Instrument host builds with ASan + UBSan"     OFF)
set(AUTOSAR_UNIT_TEST_DIRS "" CACHE STRING
    "Semicolon separated list of tests/unit sub-directories to build (empty = all, and examples)")

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()

include(cmake/Autosar.cmake)

if(CMAKE_CROSSCOMPILING)
  # Cross builds only produce the static BSW library of the demo ECU
  # configuration; tests and the simulator need a hosted environment.
  add_subdirectory(examples/demo_ecu)
else()
  if(AUTOSAR_BUILD_TESTS)
    enable_testing()
    file(GLOB _unit_test_lists CONFIGURE_DEPENDS
         ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/*/CMakeLists.txt)
    foreach(_list ${_unit_test_lists})
      get_filename_component(_dir ${_list} DIRECTORY)
      get_filename_component(_name ${_dir} NAME)
      if(NOT AUTOSAR_UNIT_TEST_DIRS OR "${_name}" IN_LIST AUTOSAR_UNIT_TEST_DIRS)
        add_subdirectory(${_dir})
      endif()
    endforeach()
  endif()
  if(AUTOSAR_UNIT_TEST_DIRS)
    return()   # focused module build: skip the example ECU and integration tests
  endif()
  if(AUTOSAR_BUILD_EXAMPLES AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/examples/demo_ecu/CMakeLists.txt)
    add_subdirectory(examples/demo_ecu)
  endif()
  # The integration tests run the demo ECU: they need its library.
  if(AUTOSAR_BUILD_TESTS AND TARGET demo_ecu_bsw
     AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/CMakeLists.txt)
    add_subdirectory(tests/integration)
  endif()
endif()
