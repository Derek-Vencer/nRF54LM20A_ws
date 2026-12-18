#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.cmake" <<'EOF'
cmake_minimum_required(VERSION 3.20)
foreach(feature IN ITEMS USB_ENUM_HS USB_DEBUG MATRIX_GPIO ENCODER_GPIO
    KEYMAP_HID RAW_API KEYMAP_STORAGE ENCODER_REMAP USB_DFU)
  option(NRF54LM20A_${feature} "test feature" OFF)
endforeach()
include("${ROLE}")
if(EXPECT_FULL AND (NOT NRF54LM20A_WIRELESS_FULL OR NOT NRF54LM20A_WIRELESS_INPUT_LAB))
  message(FATAL_ERROR "Missing full Wireless role")
endif()
foreach(feature IN ITEMS USB_ENUM_HS USB_DEBUG MATRIX_GPIO ENCODER_GPIO
    KEYMAP_HID RAW_API KEYMAP_STORAGE ENCODER_REMAP USB_DFU)
  if(EXPECT_WIRELESS AND NOT EXPECT_FULL)
    if(feature MATCHES "^(USB_ENUM_HS|USB_DEBUG|RAW_API|USB_DFU)$")
      if(NOT NRF54LM20A_${feature})
        message(FATAL_ERROR "Missing Wireless DFU feature: ${feature}")
      endif()
    elseif(NRF54LM20A_${feature})
      message(FATAL_ERROR "Unexpected Wireless DFU feature: ${feature}")
    endif()
    if(NOT NRF54LM20A_WIRELESS_INPUT_LAB)
      message(FATAL_ERROR "Missing Wireless input lab")
    endif()
    continue()
  endif()
  if(EXPECT_DFU AND NOT NRF54LM20A_${feature})
    message(FATAL_ERROR "Missing DFU feature: ${feature}")
  endif()
  if(NOT EXPECT_DFU AND NRF54LM20A_${feature})
    message(FATAL_ERROR "Unexpected legacy feature: ${feature}")
  endif()
endforeach()
EOF
role="$root/apps/custom_usb_enum/dfu_build_role.cmake"
unset NRF54LM20A_BUILD_SKU NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE NRF54LM20A_WIRELESS_FULL_TEST_ENABLE
NRF54LM20A_DFU_BUILD_ROLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
  cmake -DSYSBUILD=ON -DEXPECT_DFU=ON -DROLE="$role" -P "$tmp/test.cmake"
NRF54LM20A_DFU_BUILD_ROLE=0 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
  cmake -DSYSBUILD=OFF -DEXPECT_DFU=OFF -DROLE="$role" -P "$tmp/test.cmake"
if NRF54LM20A_DFU_BUILD_ROLE=0 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
   cmake -DSYSBUILD=ON -DEXPECT_DFU=ON -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: sysbuild without explicit role accepted" >&2; exit 1
fi
if NRF54LM20A_DFU_BUILD_ROLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=0 \
   cmake -DSYSBUILD=ON -DEXPECT_DFU=ON -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: sysbuild without test enable accepted" >&2; exit 1
fi
if NRF54LM20A_DFU_BUILD_ROLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
   cmake -DSYSBUILD=OFF -DEXPECT_DFU=ON -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: direct-boot DFU role accepted" >&2; exit 1
fi
NRF54LM20A_BUILD_SKU=JP_WIRELESS NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1 \
  NRF54LM20A_DFU_BUILD_ROLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
  cmake -DSYSBUILD=ON -DEXPECT_WIRELESS=ON -DROLE="$role" -P "$tmp/test.cmake"
if NRF54LM20A_BUILD_SKU=JP_WIRELESS NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=0 \
   NRF54LM20A_DFU_BUILD_ROLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
   cmake -DSYSBUILD=ON -DEXPECT_WIRELESS=ON -DROLE="$role" -P "$tmp/test.cmake" >"$tmp/fail" 2>&1; then
    echo "FAIL: Wireless DFU without input test enable accepted" >&2; exit 1
fi
NRF54LM20A_BUILD_SKU=JP_WIRELESS NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1 \
  NRF54LM20A_WIRELESS_FULL_TEST_ENABLE=1 NRF54LM20A_DFU_BUILD_ROLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1 \
  cmake -DSYSBUILD=ON -DEXPECT_WIRELESS=ON -DEXPECT_FULL=ON -DEXPECT_DFU=ON -DROLE="$role" -P "$tmp/test.cmake"
echo "[DFU_BUILD_ROLE_SELFTEST] PASS: wired, wireless, legacy isolation and negative gates"
