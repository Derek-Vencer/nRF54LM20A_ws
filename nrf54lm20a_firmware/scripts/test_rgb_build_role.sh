#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.cmake" <<'CMAKE'
cmake_minimum_required(VERSION 3.20)
set(EXTRA_DTC_OVERLAY_FILE "existing.overlay")
set(EXTRA_CONF_FILE "existing.conf")
include("${ROLE}")
get_filename_component(app "${ROLE}" DIRECTORY)
if(EXPECT_RGB)
  if(NOT NRF54LM20A_RGB_LAB OR NOT "${app}/rgb.overlay" IN_LIST EXTRA_DTC_OVERLAY_FILE OR
      NOT "${app}/rgb.conf" IN_LIST EXTRA_CONF_FILE OR NOT "${app}" IN_LIST DTS_ROOT)
    message(FATAL_ERROR "Tracked RGB files were not selected")
  endif()
else()
  if(NRF54LM20A_RGB_LAB OR "${app}/rgb.overlay" IN_LIST EXTRA_DTC_OVERLAY_FILE OR
      "${app}/rgb.conf" IN_LIST EXTRA_CONF_FILE)
    message(FATAL_ERROR "Unexpected RGB in disabled build")
  endif()
endif()
if(NOT "existing.overlay" IN_LIST EXTRA_DTC_OVERLAY_FILE OR NOT "existing.conf" IN_LIST EXTRA_CONF_FILE)
  message(FATAL_ERROR "Existing overlays/config fragments were lost")
endif()
CMAKE
role="$root/apps/custom_usb_enum/rgb_build_role.cmake"
# Deliberately set an unusable obsolete override; the tracked file must win.
export NRF54LM20A_RGB_OVERLAY=/nonexistent/obsolete-overlay
export NRF54LM20A_USB_TEST_ENABLE=1
NRF54LM20A_RGB_TEST_ENABLE= cmake -DNRF54LM20A_USB_DFU=ON -DEXPECT_RGB=ON -DROLE="$role" -P "$tmp/test.cmake"
NRF54LM20A_RGB_TEST_ENABLE=1 cmake -DNRF54LM20A_USB_DFU=ON -DEXPECT_RGB=ON -DROLE="$role" -P "$tmp/test.cmake"
NRF54LM20A_RGB_TEST_ENABLE=0 cmake -DNRF54LM20A_USB_DFU=ON -DEXPECT_RGB=OFF -DROLE="$role" -P "$tmp/test.cmake"
NRF54LM20A_RGB_TEST_ENABLE= cmake -DNRF54LM20A_USB_DFU=OFF -DEXPECT_RGB=OFF -DROLE="$role" -P "$tmp/test.cmake"
if NRF54LM20A_RGB_TEST_ENABLE=1 cmake -DNRF54LM20A_USB_DFU=OFF -DEXPECT_RGB=OFF -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: RGB accepted in direct-boot role" >&2; exit 1
fi
if NRF54LM20A_USB_TEST_ENABLE=0 NRF54LM20A_RGB_TEST_ENABLE=1 cmake -DNRF54LM20A_USB_DFU=ON -DEXPECT_RGB=ON -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: RGB accepted without USB test enable" >&2; exit 1
fi
if NRF54LM20A_RGB_TEST_ENABLE=2 cmake -DNRF54LM20A_USB_DFU=ON -DEXPECT_RGB=ON -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: invalid RGB option accepted" >&2; exit 1
fi
echo "[RGB_BUILD_ROLE_SELFTEST] PASS: tracked overlay, DFU default, opt-out, legacy isolation, three negative gates"
