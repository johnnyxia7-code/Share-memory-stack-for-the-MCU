# Helper functions shared by every target of the stack.
#
#   autosar_module_sources(<out-var> <Module>...)
#       Collects bsw/<Module>/*.c for each listed module.
#
#   autosar_set_warnings(<target>)
#       Applies the project warning set (and sanitizers when enabled).
#
#   autosar_add_unit_test(NAME <name> SOURCES <files>... MODULES <Module>...
#                         [INCLUDES <dirs>...] [DEFINES <defs>...])
#       Builds one host test executable from the listed BSW modules plus the
#       test sources and registers it with CTest.  The directory of the calling
#       CMakeLists.txt comes first on the include path, so the <Module>_Cfg.h
#       files placed next to the test configure the modules under test.

get_filename_component(AUTOSAR_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

file(GLOB _autosar_bsw_entries LIST_DIRECTORIES true "${AUTOSAR_ROOT}/bsw/*")
set(AUTOSAR_BSW_INCLUDE_DIRS "")
foreach(_entry ${_autosar_bsw_entries})
  if(IS_DIRECTORY "${_entry}")
    list(APPEND AUTOSAR_BSW_INCLUDE_DIRS "${_entry}")
  endif()
endforeach()

function(autosar_module_sources out_var)
  set(_sources "")
  foreach(_module ${ARGN})
    if(NOT IS_DIRECTORY "${AUTOSAR_ROOT}/bsw/${_module}")
      message(FATAL_ERROR "Unknown BSW module '${_module}' (no directory bsw/${_module})")
    endif()
    file(GLOB _module_sources CONFIGURE_DEPENDS "${AUTOSAR_ROOT}/bsw/${_module}/*.c")
    list(APPEND _sources ${_module_sources})
  endforeach()
  set(${out_var} "${_sources}" PARENT_SCOPE)
endfunction()

function(autosar_set_warnings target)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE
      -Wall -Wextra -Wpedantic -Wshadow -Wundef -Wstrict-prototypes
      -Wpointer-arith -Wwrite-strings)
    if(AUTOSAR_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
    if(AUTOSAR_SANITIZE AND NOT CMAKE_CROSSCOMPILING)
      target_compile_options(${target} PRIVATE
        -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
      target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
endfunction()

function(autosar_add_unit_test)
  cmake_parse_arguments(T "" "NAME" "SOURCES;MODULES;INCLUDES;DEFINES" ${ARGN})
  if(NOT T_NAME OR NOT T_SOURCES)
    message(FATAL_ERROR "autosar_add_unit_test: NAME and SOURCES are required")
  endif()
  autosar_module_sources(_module_sources ${T_MODULES})
  add_executable(${T_NAME} ${T_SOURCES} ${_module_sources})
  # Critical sections: use the real SchM (which needs Os) only when the test
  # asks for it, otherwise link the nesting-counter stub.
  if(NOT "SchM" IN_LIST T_MODULES)
    target_sources(${T_NAME} PRIVATE "${AUTOSAR_ROOT}/tests/framework/SchM_Stub.c")
  endif()
  target_include_directories(${T_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${T_INCLUDES}
    "${AUTOSAR_ROOT}/tests/framework"
    ${AUTOSAR_BSW_INCLUDE_DIRS})
  if(T_DEFINES)
    target_compile_definitions(${T_NAME} PRIVATE ${T_DEFINES})
  endif()
  autosar_set_warnings(${T_NAME})
  add_test(NAME ${T_NAME} COMMAND ${T_NAME})
endfunction()
