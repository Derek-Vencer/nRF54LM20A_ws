#!/usr/bin/env bash
# Explicit signed Dongle-only build. No programming operation.
set -euo pipefail
app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
sdk="${NRF54LM20A_SDK_ROOT:-$HOME/ncs/v3.4.3}"
key="${NRF54LM20A_DONGLE_DFU_SIGN_KEY:?Set dedicated Dongle P-256 private key}"
wired="${NRF54LM20A_DFU_SIGN_KEY:?Set existing wired key for separation check}"
wireless="${NRF54LM20A_WIRELESS_DFU_SIGN_KEY:?Set existing wireless key for separation check}"
v="${1:-0.1.7.0}"
[[ "$v" =~ ^0\.1\.7\.[0-9]{1,3}$ ]] || { echo "Expected 0.1.7.N"; exit 2; }
[[ "$key" = /* && "$wired" = /* && "$wireless" = /* ]] || exit 2
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}/DONGLE_DFU_V${v//./_}"
release="$app/../Release/v0.3.0.51/DONGLE_DFU/v$v"
cd "$sdk"
[[ "$(git -C nrf rev-parse HEAD)" == "$(git -C nrf rev-parse 'refs/tags/v3.4.3^{commit}')" ]]
[[ "$(west topdir)" == "$(pwd -P)" ]]
mkdir -p "$out-private"
python3 "$app/scripts/dfu_package.py" distinct "$wired" "$key"
python3 "$app/scripts/dfu_package.py" distinct "$wireless" "$key"
python3 "$app/scripts/dfu_package.py" public "$key" "$out-private/dfu_public.h"
python3 "$app/scripts/dongle_dfu_package.py" config "$v" "$out-private/version.conf"
export NRF54LM20A_DONGLE_DFU_BUILD=1 NRF54LM20A_DONGLE_VERSION="v$v"
export NRF54LM20A_DONGLE_VERSION_CONF="$out-private/version.conf"
export NRF54LM20A_DONGLE_PUBLIC_HEADER="$out-private/dfu_public.h"
export NRF54LM20A_DONGLE_RELEASE="$(python3 "$app/scripts/dongle_dfu_package.py" release "$v")"
west build -p always --sysbuild -b nrf54lm20a_dongle/nrf54lm20a/cpuapp -d "$out" "$app/apps/dongle_rf_probe" -- \
    -DBOARD_ROOT="$app" -DSB_CONFIG_PARTITION_MANAGER=n \
    -DSB_CONFIG_BOOTLOADER_MCUBOOT=y -DSB_CONFIG_MCUBOOT_MODE_SWAP_USING_OFFSET=y \
    -DSB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\""$key"\"
python3 "$app/scripts/dongle_dfu_package.py" build "$key" "$out" "$v" "$release"
