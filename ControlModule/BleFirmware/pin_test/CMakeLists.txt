# STM line continuity test image for the BLE bridge (nRF52805).
# Not the bridge firmware: no BLE, no UART. See README.md.
cmake_minimum_required(VERSION 3.20.0)

# Reuse the bridge's custom board (boards/timetaker/tt_ble).
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
list(APPEND DTS_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(timetaker_ble_pin_test)

target_sources(app PRIVATE src/main.c)
