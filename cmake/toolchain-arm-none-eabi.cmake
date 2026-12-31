# Toolchain file for bare-metal ARM Cortex-M targets (GNU Arm Embedded).
#
#   cmake -S . -B build-arm -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-none-eabi.cmake
#   cmake --build build-arm
#
# Select the core with -DAUTOSAR_ARM_CPU=cortex-m7 etc. (default cortex-m4).
# The build produces the static library of the demo ECU configuration
# (libdemo_ecu_bsw.a); the hardware ports Can_Hw, Fls_Hw and Mcu_Hw and the
# start-up code belong to the board project that links it.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_AR arm-none-eabi-ar)
set(CMAKE_RANLIB arm-none-eabi-ranlib)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT AUTOSAR_ARM_CPU)
  set(AUTOSAR_ARM_CPU cortex-m4)
endif()

set(CMAKE_C_FLAGS_INIT "-mcpu=${AUTOSAR_ARM_CPU} -mthumb -ffunction-sections -fdata-sections -ffreestanding")
set(CMAKE_C_FLAGS_RELEASE_INIT "-Os")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
