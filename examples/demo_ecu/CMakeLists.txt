# Demo ECU: every BSW module of the stack with one configuration, the RTE and
# three example software components.
#
#   demo_ecu_bsw   static library: BSW + configuration + RTE + SWCs + integration code
#   demo_ecu       host executable: the ECU on the simulation ports with a scripted
#                  CAN tester and application core
#   demo_ecu.elf   the same program as Cortex-M4 firmware for QEMU
#                  (cross build with -DAUTOSAR_BOARD=qemu-mps2)

set(DEMO_ECU_DIR ${CMAKE_CURRENT_SOURCE_DIR})

set(DEMO_ECU_MODULES
    Det Os SchM EcuM BswM Mcu
    Can CanIf CanTp CanSM CanNm Nm ComM
    PduR Com LdCom CddShm
    ComXf SomeIpXf E2EXf E2E Crc
    Dcm Dem FiM
    Fls Fee MemIf NvM)
autosar_module_sources(DEMO_ECU_BSW_SOURCES ${DEMO_ECU_MODULES})

file(GLOB DEMO_ECU_APP_SOURCES CONFIGURE_DEPENDS
     ${DEMO_ECU_DIR}/config/*.c
     ${DEMO_ECU_DIR}/rte/*.c
     ${DEMO_ECU_DIR}/swc/*.c
     ${DEMO_ECU_DIR}/integration/*.c)

set(DEMO_ECU_INCLUDE_DIRS
    ${DEMO_ECU_DIR}/config
    ${DEMO_ECU_DIR}/rte
    ${DEMO_ECU_DIR}/integration
    ${AUTOSAR_BSW_INCLUDE_DIRS})

add_library(demo_ecu_bsw STATIC ${DEMO_ECU_BSW_SOURCES} ${DEMO_ECU_APP_SOURCES})
target_include_directories(demo_ecu_bsw PUBLIC ${DEMO_ECU_INCLUDE_DIRS})
autosar_set_warnings(demo_ecu_bsw)

set(DEMO_ECU_SIM_SOURCES
    ${AUTOSAR_ROOT}/platform/sim/Can_Hw_Sim.c
    ${AUTOSAR_ROOT}/platform/sim/Fls_Hw_Sim.c
    ${AUTOSAR_ROOT}/platform/sim/Mcu_Hw_Sim.c
    ${DEMO_ECU_DIR}/sim/DemoSim.c)

if(CMAKE_CROSSCOMPILING)
  # Target build: add the CPU port; the board specific ports (Can_Hw, Fls_Hw,
  # Mcu_Hw) are provided by the project that links this library.
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm")
    target_sources(demo_ecu_bsw PRIVATE ${AUTOSAR_ROOT}/platform/cortex-m/Os_Port_CortexM.c)
    target_include_directories(demo_ecu_bsw PUBLIC ${AUTOSAR_ROOT}/platform/cortex-m)
  endif()

  if(AUTOSAR_BOARD STREQUAL "qemu-mps2")
    # Emulated Cortex-M4 board: the guided demo runs as firmware on QEMU with
    # the simulated peripherals and the harness, timed by the SysTick interrupt.
    #   qemu-system-arm -M mps2-an386 -nographic -semihosting -icount shift=5 -kernel demo_ecu.elf
    set(_board_dir ${AUTOSAR_ROOT}/platform/qemu-mps2)
    target_sources(demo_ecu_bsw PRIVATE ${DEMO_ECU_SIM_SOURCES} ${_board_dir}/DemoSim_Port_Qemu.c)
    target_include_directories(demo_ecu_bsw PUBLIC ${AUTOSAR_ROOT}/platform/sim ${DEMO_ECU_DIR}/sim)
    target_compile_definitions(demo_ecu_bsw PRIVATE OS_PORT_CORTEXM_BENCH)

    add_executable(demo_ecu.elf ${DEMO_ECU_DIR}/sim/main.c ${_board_dir}/startup.c)
    target_link_libraries(demo_ecu.elf PRIVATE demo_ecu_bsw)
    target_link_options(demo_ecu.elf PRIVATE
        -T${_board_dir}/mps2_an386.ld -nostartfiles --specs=nano.specs --specs=rdimon.specs
        -Wl,--gc-sections -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/demo_ecu.map)
    set_target_properties(demo_ecu.elf PROPERTIES LINK_DEPENDS ${_board_dir}/mps2_an386.ld)
    autosar_set_warnings(demo_ecu.elf)
  endif()
  return()
endif()

# Host build: the simulation ports and the harness (virtual CAN tester,
# application core on the shared memory channel) become part of the library,
# which is also what the integration tests link.
target_sources(demo_ecu_bsw PRIVATE
    ${DEMO_ECU_SIM_SOURCES}
    ${AUTOSAR_ROOT}/platform/sim/Os_Port_Sim.c
    ${DEMO_ECU_DIR}/sim/DemoSim_Port_Host.c)
target_include_directories(demo_ecu_bsw PUBLIC ${AUTOSAR_ROOT}/platform/sim ${DEMO_ECU_DIR}/sim)

add_executable(demo_ecu ${DEMO_ECU_DIR}/sim/main.c)
target_link_libraries(demo_ecu PRIVATE demo_ecu_bsw)
autosar_set_warnings(demo_ecu)
