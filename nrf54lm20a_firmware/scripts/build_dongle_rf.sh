#!/usr/bin/env bash
set -euo pipefail
app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
sdk="${NRF54LM20A_SDK_ROOT:-$HOME/ncs/v3.4.3}"
role="${1:-rf}"
case "$role" in
  systick) dest=RF_DONGLE_USB_SYSTICK_V013; file=dongle_v0.1.3_usb_systick.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/systick.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay");;
  usb-only) dest=RF_DONGLE_USB_ONLY_V012; file=dongle_v0.1.2_usb_only.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/usb_only.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay");;
  rf) dest=RF_DONGLE_PROBE_V012; file=dongle_v0.1.2_probe.hex; extra=();;
  *) echo "Usage: bash scripts/build_dongle_rf.sh [systick|usb-only|rf]" >&2; exit 2;;
esac
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}/$dest"
command -v west >/dev/null || { echo "Launch NCS v3.4.3 toolchain shell first"; exit 1; }
cd "$sdk"
[[ "$(git -C nrf rev-parse HEAD)" == "$(git -C nrf rev-parse 'refs/tags/v3.4.3^{commit}')" ]]
[[ "$(west topdir)" == "$(pwd -P)" ]]
west build -p always --no-sysbuild -b nrf54lm20a_dongle/nrf54lm20a/cpuapp -d "$out" "$app/apps/dongle_rf_probe" "${extra[@]}"
test -s "$out/zephyr/zephyr.hex"
if [[ "$role" == systick ]]; then
    grep -qx "CONFIG_CORTEX_M_SYSTICK=y" "$out/zephyr/.config" || { echo "ERROR: SysTick not selected; refusing export"; exit 1; }
    if grep -Eq '^CONFIG_(NRF_GRTC_TIMER|NRF_GRTC_START_SYSCOUNTER|ESB)=y$' "$out/zephyr/.config"; then
        echo "ERROR: GRTC or ESB still enabled; refusing export"; exit 1
    fi
    grep -qx "CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC=128000000" "$out/zephyr/.config" || { echo "ERROR: diagnostic SysTick clock must be 128 MHz; refusing export"; exit 1; }
    grep -qx "CONFIG_TICKLESS_KERNEL=y" "$out/zephyr/.config" || { echo "ERROR: diagnostic SysTick requires tickless kernel; refusing export"; exit 1; }
    grep -qx "CONFIG_SYSTEM_TIMER_LPM_COMPANION_NONE=y" "$out/zephyr/.config" || { echo "ERROR: diagnostic SysTick must not require low-power companion; refusing export"; exit 1; }
    grep -E '^CONFIG_(CORTEX_M_SYSTICK|SYS_CLOCK_HW_CYCLES_PER_SEC|SYS_CLOCK_TICKS_PER_SEC|SYSTEM_TIMER_LPM_COMPANION_NONE)=' "$out/zephyr/.config"
else
    grep -qx "CONFIG_NRF_GRTC_TIMER_SOURCE_LFLPRC=y" "$out/zephyr/.config" || { echo "ERROR: GRTC LFLPRC selection not applied; refusing export"; exit 1; }
fi
release="$app/../Release/v0.3.0.47/DONGLE_RF_PROBE"
mkdir -p "$release"
cp "$out/zephyr/zephyr.hex" "$release/$file"
(cd "$release" && sha256sum "$file" > "$file.sha256")
echo "Compile-test only; review board rails, current and flash map. Never use this HEX on keyboard."
echo "Release: $release/$file"
