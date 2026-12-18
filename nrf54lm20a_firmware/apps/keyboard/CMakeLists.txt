cmake_minimum_required(VERSION 3.20.0)
list(APPEND BOARD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(nrf54lm20a_keyboard_bringup)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION.txt" NRF54LM20A_FW_VERSION LIMIT_COUNT 1)
target_compile_definitions(app PRIVATE NRF54LM20A_FW_VERSION=\"${NRF54LM20A_FW_VERSION}\")
target_include_directories(app PRIVATE ../../common ../../drivers/matrix ../../subsystems/usb_hid ../../subsystems/ble_hid ../../subsystems/rf_esb ../../subsystems/mode_manager ../../drivers/rgb ../../drivers/lcd ../../drivers/controls ../../subsystems/power ../../subsystems/dfu)
target_sources(app PRIVATE src/main.c ../../common/bringup.c
    ../../drivers/matrix/matrix_scan.c ../../drivers/matrix/matrix_selftest.c
    ../../drivers/matrix/matrix_filter.c ../../drivers/matrix/matrix_filter_selftest.c
    ../../subsystems/usb_hid/hid_report.c ../../subsystems/usb_hid/hid_selftest.c
    ../../subsystems/ble_hid/ble_report.c
    ../../subsystems/rf_esb/rf_frame.c
    ../../subsystems/mode_manager/mode_manager.c ../../subsystems/mode_manager/mode_selftest.c
    ../../drivers/rgb/rgb_core.c ../../drivers/rgb/rgb_selftest.c
    ../../drivers/rgb/chroma.c ../../drivers/rgb/chroma_selftest.c
    ../../drivers/lcd/lcd_sync.c ../../drivers/lcd/lcd_selftest.c
    ../../drivers/controls/controls.c ../../drivers/controls/controls_selftest.c
    ../../subsystems/power/power_policy.c ../../subsystems/power/power_selftest.c
    ../../subsystems/dfu/dfu_policy.c ../../subsystems/dfu/dfu_selftest.c)
