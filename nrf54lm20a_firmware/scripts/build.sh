#!/usr/bin/env bash
# Build only. Never flashes or changes SDK contents.
set -euo pipefail

app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
sdk="${NRF54LM20A_SDK_ROOT:-$HOME/ncs/v3.4.3}"
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}"
role="${1:-all}"
# Explicit SKU aliases; legacy role names and output locations stay intact.
unset NRF54LM20A_BUILD_SKU
sku=LEGACY
case "$role" in
    JP_WIRE) sku=JP_WIRE; role=custom-usb-dfu-debug ;;
    JP_WIRELESS) sku=JP_WIRELESS; role=wireless-bsp ;;
esac
if [[ "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then
    [[ "$sku" == JP_WIRELESS && "${NRF54LM20A_WIRELESS_CHANNEL_TEST_ENABLE:-0}" == 1 && "${NRF54LM20A_WIRELESS_FULL_TEST_ENABLE:-0}" == 1 && "${NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE:-0}" == 1 && "${NRF54LM20A_WIRELESS_RGB_TEST_ENABLE:-0}" == 1 ]] || { echo "PTX lab requires full JP_WIRELESS, input/RGB and BLE flags"; exit 2; }
elif [[ "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" != 0 ]]; then
    echo "NRF54LM20A_RF_PTX_TEST_ENABLE must be 0 or 1"; exit 2
fi
if [[ "$sku" != LEGACY ]]; then
    export NRF54LM20A_BUILD_SKU="$sku" NRF54LM20A_USB_DEBUG_LOG="${NRF54LM20A_USB_DEBUG_LOG:-1}"
fi
dk="nrf54lm20dk/nrf54lm20a/cpuapp"
custom="nrf54lm20a_kbd/nrf54lm20a/cpuapp"

case "$role" in
    all|regression|wireless-bsp|keyboard|dongle|custom-keyboard|usb-dk|usb-dk-8k|ble-dk|rf-ptx-dk|rf-prx-dk|dongle-bridge-dk|custom-usb-enum|custom-usb-hs|custom-usb-debug|custom-matrix-debug|custom-encoder-debug|custom-keymap-debug|custom-api-debug|custom-storage-debug|custom-keyboard-test-debug|custom-usb-dfu-debug) ;;
    *) echo "Usage: bash scripts/build.sh [JP_WIRE|JP_WIRELESS|all|regression|keyboard|dongle|custom-keyboard|usb-dk|usb-dk-8k|ble-dk|rf-ptx-dk|rf-prx-dk|dongle-bridge-dk|custom-usb-enum|custom-usb-hs|custom-usb-debug|custom-matrix-debug|custom-encoder-debug|custom-keymap-debug|custom-api-debug|custom-storage-debug|custom-keyboard-test-debug|custom-usb-dfu-debug]" >&2; exit 2 ;;
esac
command -v west >/dev/null || {
    echo "ERROR: launch Nordic v3.4.3 toolchain shell first." >&2; exit 1;
}
[[ -d "$sdk/nrf" && -d "$sdk/zephyr" ]] || {
    echo "ERROR: SDK not found: $sdk" >&2; exit 1;
}
revision="$(git -C "$sdk/nrf" rev-parse HEAD)"
expected="$(git -C "$sdk/nrf" rev-parse 'refs/tags/v3.4.3^{commit}')" || {
    echo "ERROR: Cannot verify NCS v3.4.3 tag." >&2; exit 1;
}
[[ "$revision" == "$expected" ]] || {
    echo "ERROR: SDK HEAD is not v3.4.3." >&2; exit 1;
}
cd "$sdk"
sdk="$(pwd -P)"
[[ "$(west topdir)" == "$sdk" ]] || {
    echo "ERROR: west workspace does not match SDK directory." >&2; exit 1;
}
mkdir -p "$out"
out="$(cd -- "$out" && pwd -P)"

build_one() {
    local target="$1" name="$2" dest="$3"
    shift 3
    echo "=== $name | $target ==="
    west build -p always --no-sysbuild -b "$target" -d "$out/$dest" "$app/apps/$name" "$@"
    test -s "$out/$dest/zephyr/zephyr.hex"
    ls -lh "$out/$dest/zephyr/zephyr.hex"
}
case "$role" in
    regression)
        build_one "$dk" keyboard keyboard
        build_one "$dk" dongle dongle
        build_one "$custom" keyboard keyboard_custom
        build_one "$dk" usb_dk usb_dk -- -DNRF54LM20A_USB_RATE_TEST=OFF
        build_one "$dk" usb_dk usb_dk_8k -- -DNRF54LM20A_USB_RATE_TEST=ON
        build_one "$dk" ble_dk ble_dk
        build_one "$dk" rf_dk rf_ptx_dk -- -DNRF54LM20A_RF_ROLE=PTX
        build_one "$dk" rf_dk rf_prx_dk -- -DNRF54LM20A_RF_ROLE=PRX
        build_one "$dk" dongle_bridge_dk dongle_bridge_dk
        ;;
    all)
        build_one "$dk" keyboard keyboard
        build_one "$dk" dongle dongle
        ;;
    keyboard) build_one "$dk" keyboard keyboard ;;
    dongle) build_one "$dk" dongle dongle ;;
    custom-keyboard) build_one "$custom" keyboard keyboard_custom ;;
    usb-dk) build_one "$dk" usb_dk usb_dk -- -DNRF54LM20A_USB_RATE_TEST=OFF ;;
    usb-dk-8k) build_one "$dk" usb_dk usb_dk_8k -- -DNRF54LM20A_USB_RATE_TEST=ON ;;
    ble-dk) build_one "$dk" ble_dk ble_dk ;;
    rf-ptx-dk) build_one "$dk" rf_dk rf_ptx_dk -- -DNRF54LM20A_RF_ROLE=PTX ;;
    rf-prx-dk) build_one "$dk" rf_dk rf_prx_dk -- -DNRF54LM20A_RF_ROLE=PRX ;;
    dongle-bridge-dk) build_one "$dk" dongle_bridge_dk dongle_bridge_dk ;;
    custom-usb-enum) build_one "$custom" custom_usb_enum keyboard_custom_usb_enum -- -DNRF54LM20A_USB_ENUM_HS=OFF ;;
    custom-usb-hs) build_one "$custom" custom_usb_enum keyboard_custom_usb_hs -- -DNRF54LM20A_USB_ENUM_HS=ON ;;
    custom-usb-debug) build_one "$custom" custom_usb_enum keyboard_custom_usb_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON ;;
    custom-matrix-debug) build_one "$custom" custom_usb_enum keyboard_custom_matrix_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON -DNRF54LM20A_MATRIX_GPIO=ON ;;
    custom-encoder-debug) build_one "$custom" custom_usb_enum keyboard_custom_encoder_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON -DNRF54LM20A_MATRIX_GPIO=ON -DNRF54LM20A_ENCODER_GPIO=ON ;;
    custom-keymap-debug) build_one "$custom" custom_usb_enum keyboard_custom_keymap_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON -DNRF54LM20A_MATRIX_GPIO=ON -DNRF54LM20A_ENCODER_GPIO=ON -DNRF54LM20A_KEYMAP_HID=ON ;;
    custom-api-debug) build_one "$custom" custom_usb_enum keyboard_custom_api_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON -DNRF54LM20A_MATRIX_GPIO=ON -DNRF54LM20A_ENCODER_GPIO=ON -DNRF54LM20A_KEYMAP_HID=ON -DNRF54LM20A_RAW_API=ON ;;
    custom-storage-debug) build_one "$custom" custom_usb_enum keyboard_custom_storage_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON -DNRF54LM20A_MATRIX_GPIO=ON -DNRF54LM20A_ENCODER_GPIO=ON -DNRF54LM20A_KEYMAP_HID=ON -DNRF54LM20A_RAW_API=ON -DNRF54LM20A_KEYMAP_STORAGE=ON ;;
    custom-keyboard-test-debug) build_one "$custom" custom_usb_enum keyboard_custom_keyboard_test_debug -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON -DNRF54LM20A_MATRIX_GPIO=ON -DNRF54LM20A_ENCODER_GPIO=ON -DNRF54LM20A_KEYMAP_HID=ON -DNRF54LM20A_RAW_API=ON -DNRF54LM20A_KEYMAP_STORAGE=ON -DNRF54LM20A_ENCODER_REMAP=ON ;;
    wireless-bsp)
        [[ "$sku" == JP_WIRELESS ]] || { echo "Use JP_WIRELESS"; exit 2; }
        case "${NRF54LM20A_WIRELESS_FULL_TEST_ENABLE:-0}" in
            0) export NRF54LM20A_MATRIX_TEST_ENABLE=0 NRF54LM20A_MATRIX_FULL_R=0 ;;
            1)
                [[ "${NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE:-0}" == 1 && "${NRF54LM20A_WIRELESS_POWER_TEST_ENABLE:-0}" == 1 ]] || { echo "Full JP requires input and power test enable"; exit 2; }
                export NRF54LM20A_MATRIX_TEST_ENABLE=1 NRF54LM20A_MATRIX_FULL_R=1
                export NRF54LM20A_ENCODER_TEST_ENABLE=1 NRF54LM20A_ENCODER_REMAP_TEST_ENABLE=1
                export NRF54LM20A_KEYMAP_TEST_ENABLE=1 NRF54LM20A_RAW_API_TEST_ENABLE=1 NRF54LM20A_STORAGE_TEST_ENABLE=1
                ;;
            *) echo "WIRELESS_FULL_TEST_ENABLE must be 0 or 1"; exit 2 ;;
        esac
        case "${NRF54LM20A_WIRELESS_RGB_TEST_ENABLE:-0}" in
            0) export NRF54LM20A_RGB_TEST_ENABLE=0 ;;
            1)
                [[ "${NRF54LM20A_WIRELESS_FULL_TEST_ENABLE:-0}" == 1 && "${NRF54LM20A_WIRELESS_POWER_TEST_ENABLE:-0}" == 1 ]] || { echo "Wireless RGB requires full USB keyboard and power bench"; exit 2; }
                export NRF54LM20A_RGB_TEST_ENABLE=1
                ;;
            *) echo "WIRELESS_RGB_TEST_ENABLE must be 0 or 1"; exit 2 ;;
        esac
        case "${NRF54LM20A_WIRELESS_POWER_TEST_ENABLE:-0}" in
            0) ;;
            1) [[ "${NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE:-0}" == 1 ]] || { echo "Power lab requires signed input lab"; exit 2; } ;;
            *) echo "NRF54LM20A_WIRELESS_POWER_TEST_ENABLE must be 0 or 1"; exit 2 ;;
        esac
        case "${NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE:-0}" in
            0)
                export NRF54LM20A_USB_TEST_ENABLE=0
                build_one "$custom" custom_usb_enum JP_WIRELESS -- -DNRF54LM20A_USB_ENUM_HS=ON -DNRF54LM20A_USB_DEBUG=ON
                ;;
            1)
                [[ "${NRF54LM20A_USB_TEST_ENABLE:-0}" == 1 ]] || { echo "Explicit USB test enable required"; exit 2; }
                [[ "${NRF54LM20A_USB_DFU_TEST_ENABLE:-0}" == 1 ]] || { echo "Explicit DFU test enable required"; exit 2; }
                wired_key="${NRF54LM20A_DFU_SIGN_KEY:?Set existing wired signing key path for separation check}"
                key="${NRF54LM20A_WIRELESS_DFU_SIGN_KEY:?Set absolute path to dedicated Wireless P-256 signing key}"
                [[ "$wired_key" = /* && -f "$wired_key" && "$key" = /* && -f "$key" ]] || { echo "Invalid signing key path"; exit 2; }
                python3 "$app/scripts/dfu_package.py" distinct "$wired_key" "$key"
                dest="$out/JP_WIRELESS_GPIO_DEBUG"
                if [[ "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then
                    dest="$out/JP_WIRELESS_RF_PTX_V049_DEBUG"
                    export NRF54LM20A_DFU_TEST_VERSION="${NRF54LM20A_DFU_TEST_VERSION:-0.3.0.49}"
                    [[ "$NRF54LM20A_DFU_TEST_VERSION" == 0.3.0.49 ]] || { echo "PTX performance profile requires v0.3.0.49"; exit 2; }
                fi
                mkdir -p "$dest-private"
                export NRF54LM20A_DFU_PUBLIC_HEADER="$dest-private/dfu_public.h"
                python3 "$app/scripts/dfu_package.py" public "$key" "$NRF54LM20A_DFU_PUBLIC_HEADER"
                version="${NRF54LM20A_DFU_TEST_VERSION:-$(cat "$app/VERSION.txt")}"
                python3 "$app/scripts/dfu_package.py" version "$version" "$(cat "$app/VERSION.txt")"
                # Scope the role to this west process (including both sysbuild children).
                # App reads it before find_package(Zephyr), where overlays are selected.
                NRF54LM20A_DFU_BUILD_ROLE=1 west build -p always --sysbuild -b "$custom" -d "$dest" "$app/apps/custom_usb_enum" -- \
                    -DBOARD_ROOT="$app" -DSB_CONFIG_PARTITION_MANAGER=n \
                    -DSB_CONFIG_BOOTLOADER_MCUBOOT=y -DSB_CONFIG_MCUBOOT_MODE_SWAP_USING_OFFSET=y \
                    -DSB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\""$key"\"
                python3 "$app/scripts/dfu_package.py" build "$key" "$dest" "$version"
                if [[ "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then bash "$app/scripts/export_release.sh" JP_WIRELESS; fi
                ;;
            *) echo "NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE must be 0 or 1"; exit 2 ;;
        esac
        ;;
    custom-usb-dfu-debug)
        [[ "${NRF54LM20A_USB_DFU_TEST_ENABLE:-0}" == 1 ]] || { echo "Explicit DFU test enable required"; exit 2; }
        key="${NRF54LM20A_DFU_SIGN_KEY:?Set absolute path to private P-256 lab signing key}"
        [[ "$key" = /* && -f "$key" ]] || { echo "Invalid signing key path"; exit 2; }
        dest="$out/keyboard_custom_usb_dfu_debug"
        if [[ "$sku" == JP_WIRE ]]; then dest="$out/JP_WIRE"; fi
        mkdir -p "$dest-private"
        export NRF54LM20A_DFU_PUBLIC_HEADER="$dest-private/dfu_public.h"
        python3 "$app/scripts/dfu_package.py" public "$key" "$NRF54LM20A_DFU_PUBLIC_HEADER"
        version="${NRF54LM20A_DFU_TEST_VERSION:-$(cat "$app/VERSION.txt")}"
        python3 "$app/scripts/dfu_package.py" version "$version" "$(cat "$app/VERSION.txt")"
        # Scope the role to this west process (including both sysbuild children).
        # App reads it before find_package(Zephyr), where overlays are selected.
        NRF54LM20A_DFU_BUILD_ROLE=1 west build -p always --sysbuild -b "$custom" -d "$dest" "$app/apps/custom_usb_enum" -- \
            -DBOARD_ROOT="$app" -DSB_CONFIG_PARTITION_MANAGER=n \
            -DSB_CONFIG_BOOTLOADER_MCUBOOT=y -DSB_CONFIG_MCUBOOT_MODE_SWAP_USING_OFFSET=y \
            -DSB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\""$key"\"
        python3 "$app/scripts/dfu_package.py" build "$key" "$dest" "$version"
        ;;
esac
if [[ "$sku" == JP_WIRELESS && "${NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE:-0}" == 1 ]]; then
    if [[ "${NRF54LM20A_WIRELESS_POWER_TEST_ENABLE:-0}" == 1 ]]; then
        echo "Build complete. Battery-path bench image: charge disabled; verify rails before USB removal."
    else
        echo "Build complete. Input-only bench image: verify PCBA, supply and USB descriptor before programming; battery isolated."
    fi
else
    echo "Build complete. Compile-test images only; DO NOT flash nRF54LM20A PCBA."
fi
