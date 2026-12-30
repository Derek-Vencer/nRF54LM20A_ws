#!/usr/bin/env bash
set -euo pipefail
app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
sdk="${NRF54LM20A_SDK_ROOT:-$HOME/ncs/v3.4.3}"
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}/RF_DONGLE_PROBE"
command -v west >/dev/null || { echo "Launch NCS v3.4.3 toolchain shell first"; exit 1; }
cd "$sdk"
[[ "$(git -C nrf rev-parse HEAD)" == "$(git -C nrf rev-parse 'refs/tags/v3.4.3^{commit}')" ]]
[[ "$(west topdir)" == "$(pwd -P)" ]]
west build -p always --no-sysbuild -b nrf54lm20a_dongle/nrf54lm20a/cpuapp -d "$out" "$app/apps/dongle_rf_probe"
test -s "$out/zephyr/zephyr.hex"
release="$app/../Release/v0.3.0.47/DONGLE_RF_PROBE"
mkdir -p "$release"
cp "$out/zephyr/zephyr.hex" "$release/dongle_v0.1.0_probe.hex"
(cd "$release" && sha256sum dongle_v0.1.0_probe.hex > SHA256SUMS)
echo "Compile-test only: review Dongle BSP, rails, USB current and flash map before J-Link. Never use this HEX on keyboard."
echo "Release: $release"
