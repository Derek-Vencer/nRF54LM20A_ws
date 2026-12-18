cmake_minimum_required(VERSION 3.20.0)
list(APPEND BOARD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(nrf54lm20a_dongle_bringup)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION.txt" NRF54LM20A_FW_VERSION LIMIT_COUNT 1)
target_compile_definitions(app PRIVATE NRF54LM20A_FW_VERSION=\"${NRF54LM20A_FW_VERSION}\")
target_include_directories(app PRIVATE ../../common ../../subsystems/rf_esb)
target_sources(app PRIVATE src/main.c ../../common/bringup.c
    ../../subsystems/rf_esb/rf_frame.c ../../subsystems/rf_esb/rf_bridge.c)
