#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/drivers/matrix" -I"$root/subsystems/usb_hid" -I"$root/subsystems/ble_hid" -I"$root/subsystems/rf_esb" -I"$root/subsystems/mode_manager" -I"$root/drivers/rgb" -I"$root/drivers/lcd" -I"$root/drivers/controls" -I"$root/subsystems/power" -I"$root/subsystems/dfu" \
    "$root/drivers/matrix/matrix_scan.c" \
    "$root/drivers/matrix/matrix_selftest.c" \
    "$root/drivers/matrix/matrix_probe.c" \
    "$root/drivers/matrix/matrix_probe_selftest.c" \
    "$root/drivers/matrix/matrix_filter.c" \
    "$root/drivers/matrix/matrix_filter_selftest.c" \
    "$root/subsystems/usb_hid/hid_report.c" \
    "$root/subsystems/usb_hid/hid_selftest.c" \
    "$root/subsystems/ble_hid/ble_report.c" \
    "$root/subsystems/rf_esb/rf_frame.c" \
    "$root/subsystems/rf_esb/rf_bridge.c" \
    "$root/subsystems/mode_manager/mode_manager.c" \
    "$root/subsystems/mode_manager/mode_selftest.c" \
    "$root/drivers/rgb/rgb_core.c" \
    "$root/drivers/rgb/rgb_selftest.c" \
    "$root/drivers/rgb/chroma.c" \
    "$root/drivers/rgb/chroma_selftest.c" \
    "$root/drivers/lcd/lcd_sync.c" \
    "$root/drivers/lcd/lcd_selftest.c" \
    "$root/drivers/controls/controls.c" \
    "$root/drivers/controls/controls_selftest.c" \
    "$root/subsystems/power/power_policy.c" \
    "$root/subsystems/power/power_selftest.c" \
    "$root/subsystems/dfu/dfu_policy.c" \
    "$root/subsystems/dfu/dfu_selftest.c" \
    "$root/tests/matrix/matrix_host_main.c" \
    -o "$tmp/matrix_test"
"$tmp/matrix_test"
