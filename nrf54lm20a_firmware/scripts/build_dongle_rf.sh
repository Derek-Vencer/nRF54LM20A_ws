#!/usr/bin/env bash
set -euo pipefail
app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
sdk="${NRF54LM20A_SDK_ROOT:-$HOME/ncs/v3.4.3}"
role="${1:-rf}"
case "$role" in
  systick|systick-test1) dest=RF_DONGLE_USB_SYSTICK_V014_TEST1; file=dongle_v0.1.4_usb_systick_test1.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/systick.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/systick.overlay");;
  systick-test2) dest=RF_DONGLE_USB_SYSTICK_V014_TEST2; file=dongle_v0.1.4_usb_systick_test2.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/systick.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/systick_test2.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/systick.overlay" "-DDONGLE_TEST2_MODE=BYPASS");;
  systick-test2-control) dest=RF_DONGLE_USB_SYSTICK_V014_TEST2_CONTROL; file=dongle_v0.1.4_usb_systick_test2_control.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/systick.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/systick_test2_control.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/systick.overlay" "-DDONGLE_TEST2_MODE=CONTROL");;
  grtc-test3-lfxo) dest=RF_DONGLE_USB_GRTC_V014_TEST3_LFXO; file=dongle_v0.1.4_usb_grtc_test3_lfxo.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test3_lfxo.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay" "-DDONGLE_TEST3_MODE=LFXO");;
  grtc-test3-lfclk) dest=RF_DONGLE_USB_GRTC_V014_TEST3_LFCLK; file=dongle_v0.1.4_usb_grtc_test3_lfclk.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test3_lfclk.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay" "-DDONGLE_TEST3_MODE=LFCLK");;
  grtc-test3-lfclk-fix1) dest=RF_DONGLE_USB_GRTC_V014_TEST3_LFCLK_FIX1; file=dongle_v0.1.4_usb_grtc_test3_lfclk_fix1.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test3_lfclk_fix1.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay" "-DDONGLE_TEST3_MODE=LFCLK_FIX1");;
  grtc-test3-lfclk-fix2) dest=RF_DONGLE_USB_GRTC_V014_TEST3_LFCLK_FIX2; file=dongle_v0.1.4_usb_grtc_test3_lfclk_fix2.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test3_lfclk_fix2.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay" "-DDONGLE_TEST3_MODE=LFCLK_FIX2");;
  grtc-test3-lfclk-fix3) dest=RF_DONGLE_USB_GRTC_V014_TEST3_LFCLK_FIX3; file=dongle_v0.1.4_usb_grtc_test3_lfclk_fix3.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test3_lfclk_fix3.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay" "-DDONGLE_TEST3_MODE=LFCLK_FIX3");;
  grtc-test4-rf) dest=RF_DONGLE_USB_GRTC_V014_TEST4_RF; file=dongle_v0.1.4_grtc_test4_rf.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test4_rf.conf" "-DDONGLE_TEST3_MODE=RF_TEST4");;
  grtc-test5-rf) dest=RF_DONGLE_USB_GRTC_V015_TEST5_RF; file=dongle_v0.1.5_grtc_test5_rf.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test4_rf.conf" "-DDONGLE_TEST3_MODE=RF_TEST5");;
  grtc-test6-rf) dest=RF_DONGLE_USB_GRTC_V016_TEST6_RF; file=dongle_v0.1.6_grtc_test6_rf.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/grtc_test3.conf" "-DEXTRA_CONF_FILE=$app/apps/dongle_rf_probe/grtc_test4_rf.conf" "-DDONGLE_TEST3_MODE=RF_TEST6");;
  usb-only) dest=RF_DONGLE_USB_ONLY_V012; file=dongle_v0.1.2_usb_only.hex
    extra=(-- "-DCONF_FILE=$app/apps/dongle_rf_probe/usb_only.conf" "-DEXTRA_DTC_OVERLAY_FILE=$app/apps/dongle_rf_probe/usb_only.overlay");;
  rf) dest=RF_DONGLE_PROBE_V012; file=dongle_v0.1.2_probe.hex; extra=();;
  *) echo "Usage: bash scripts/build_dongle_rf.sh [systick-test1|systick-test2|systick-test2-control|grtc-test3-lfxo|grtc-test3-lfclk|grtc-test3-lfclk-fix1|grtc-test3-lfclk-fix2|grtc-test3-lfclk-fix3|grtc-test4-rf|grtc-test5-rf|grtc-test6-rf|systick|usb-only|rf]" >&2; exit 2;;
esac
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}/$dest"
command -v west >/dev/null || { echo "Launch NCS v3.4.3 toolchain shell first"; exit 1; }
cd "$sdk"
[[ "$(git -C nrf rev-parse HEAD)" == "$(git -C nrf rev-parse 'refs/tags/v3.4.3^{commit}')" ]]
[[ "$(west topdir)" == "$(pwd -P)" ]]
west build -p always --no-sysbuild -b nrf54lm20a_dongle/nrf54lm20a/cpuapp -d "$out" "$app/apps/dongle_rf_probe" "${extra[@]}"
test -s "$out/zephyr/zephyr.hex"
if [[ "$role" == systick* ]]; then
    grep -qx "CONFIG_HWINFO=y" "$out/zephyr/.config" || { echo "ERROR: HWINFO not enabled; refusing export"; exit 1; }
    grep -qx "CONFIG_USBD_MAX_SPEED_FULL=y" "$out/zephyr/.config" || { echo "ERROR: FS-only USB not selected; refusing export"; exit 1; }
    grep -qx "CONFIG_USBD_MSG_DEFERRED_MODE=y" "$out/zephyr/.config" || { echo "ERROR: deferred USB messages not enabled; refusing export"; exit 1; }
    if grep -qx "CONFIG_UDC_DRIVER_HIGH_SPEED_SUPPORT_ENABLED=y" "$out/zephyr/.config"; then echo "ERROR: HS enabled; refusing Test1 export"; exit 1; fi
    grep -qx "CONFIG_CORTEX_M_SYSTICK=y" "$out/zephyr/.config" || { echo "ERROR: SysTick not selected; refusing export"; exit 1; }
    if grep -Eq '^CONFIG_(NRF_GRTC_TIMER|NRF_GRTC_START_SYSCOUNTER|ESB)=y$' "$out/zephyr/.config"; then
        echo "ERROR: GRTC or ESB still enabled; refusing export"; exit 1
    fi
    grep -qx "CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC=128000000" "$out/zephyr/.config" || { echo "ERROR: diagnostic SysTick clock must be 128 MHz; refusing export"; exit 1; }
    grep -qx "CONFIG_TICKLESS_KERNEL=y" "$out/zephyr/.config" || { echo "ERROR: diagnostic SysTick requires tickless kernel; refusing export"; exit 1; }
    grep -qx "CONFIG_SYSTEM_TIMER_LPM_COMPANION_NONE=y" "$out/zephyr/.config" || { echo "ERROR: diagnostic SysTick must not require low-power companion; refusing export"; exit 1; }
    if [[ "$role" == systick-test2* ]]; then
        grep -qx "CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=16384" "$out/zephyr/.config" || { echo "ERROR: Test2 RTT buffer mismatch"; exit 1; }
        if [[ "$role" == systick-test2 ]]; then
            grep -qx "CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK=y" "$out/zephyr/.config" || { echo "ERROR: WFI bypass hook disabled; refusing Test2 export"; exit 1; }
        elif grep -qx "CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK=y" "$out/zephyr/.config"; then
            echo "ERROR: idle hook active in WFI control; refusing export"; exit 1
        fi
    elif grep -qx "CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK=y" "$out/zephyr/.config"; then
        echo "ERROR: unexpected ARM Idle Hook in Test1; refusing export"; exit 1
    fi
    grep -E '^CONFIG_(CORTEX_M_SYSTICK|SYS_CLOCK_HW_CYCLES_PER_SEC|SYS_CLOCK_TICKS_PER_SEC|SYSTEM_TIMER_LPM_COMPANION_NONE|ARM_ON_ENTER_CPU_IDLE_HOOK|SEGGER_RTT_BUFFER_SIZE_UP)=' "$out/zephyr/.config"
elif [[ "$role" == grtc-test3-* || "$role" == grtc-test4-rf || "$role" == grtc-test5-rf || "$role" == grtc-test6-rf ]]; then
    cfg="$out/zephyr/.config"
    for sym in NRF_GRTC_TIMER NRF_GRTC_START_SYSCOUNTER TICKLESS_KERNEL HWINFO USBD_MAX_SPEED_FULL USBD_MSG_DEFERRED_MODE; do
        grep -qx "CONFIG_${sym}=y" "$cfg" || { echo "ERROR: Test3 requires $sym; refusing export"; exit 1; }
    done
    if grep -Eq '^CONFIG_(CORTEX_M_SYSTICK|PM|UDC_DRIVER_HIGH_SPEED_SUPPORT_ENABLED)=y$' "$cfg"; then
        echo "ERROR: unexpected Test3 option; refusing export"; exit 1
    fi
    if [[ "$role" == grtc-test4-rf || "$role" == grtc-test5-rf || "$role" == grtc-test6-rf ]]; then
        grep -qx "CONFIG_ESB=y" "$cfg"
        grep -qx "CONFIG_ESB_CLOCK_INIT=y" "$cfg"
        grep -qx "CONFIG_ESB_MAX_PAYLOAD_LENGTH=32" "$cfg"
        if grep -Eq '^CONFIG_(ESB_MPSL_TIMESLOT|BT)=y$' "$cfg"; then
            echo "ERROR: Test4 must use standalone ESB; refusing export"; exit 1
        fi
    elif grep -qx "CONFIG_ESB=y" "$cfg"; then
        echo "ERROR: RF enabled in Test3; refusing export"; exit 1
    fi
    if [[ "$role" == grtc-test3-lfclk-fix1 || "$role" == grtc-test3-lfclk-fix2 ]]; then
        grep -qx "CONFIG_DONGLE_TEST3_IDLE_BYPASS=y" "$cfg"
        grep -qx "CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK=y" "$cfg"
    elif grep -Eq '^CONFIG_(DONGLE_TEST3_IDLE_BYPASS|ARM_ON_ENTER_CPU_IDLE_HOOK)=y$' "$cfg"; then
        echo "ERROR: unexpected idle hook in Test3 control; refusing export"; exit 1
    fi
    grep -qx "CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=16384" "$cfg"
    if [[ "$role" == grtc-test3-lfxo ]]; then
        grep -qx "CONFIG_NRF_GRTC_TIMER_SOURCE_LFXO=y" "$cfg"
    else
        grep -qx "CONFIG_NRF_GRTC_TIMER_SOURCE_SYSTEM_LFCLK=y" "$cfg"
    fi
    if [[ "$role" == grtc-test3-lfclk-fix2 || "$role" == grtc-test3-lfclk-fix3 || "$role" == grtc-test4-rf || "$role" == grtc-test5-rf || "$role" == grtc-test6-rf ]]; then
        grep -qx "CONFIG_CLOCK_CONTROL_NRF_K32SRC_RC=y" "$cfg" || { echo "ERROR: LFCLK RC not selected; refusing export"; exit 1; }
        if grep -qx "CONFIG_CLOCK_CONTROL_NRF_K32SRC_XTAL=y" "$cfg"; then
            echo "ERROR: LFCLK XTAL still selected; refusing export"; exit 1
        fi
    fi
    grep -E '^CONFIG_(NRF_GRTC.*|CLOCK_CONTROL.*|SYS_CLOCK_HW_CYCLES_PER_SEC|SYS_CLOCK_TICKS_PER_SEC|SEGGER_RTT_BUFFER_SIZE_UP|ARM_ON_ENTER_CPU_IDLE_HOOK|DONGLE_TEST3_IDLE_BYPASS)=' "$cfg"
else
    grep -qx "CONFIG_NRF_GRTC_TIMER_SOURCE_LFLPRC=y" "$out/zephyr/.config" || { echo "ERROR: GRTC LFLPRC selection not applied; refusing export"; exit 1; }
fi
release="$app/../Release/v0.3.0.47/DONGLE_RF_PROBE"
if [[ "$role" == grtc-test5-rf ]]; then release="$app/../Release/v0.3.0.48/DONGLE_RF_PROBE"; fi
if [[ "$role" == grtc-test6-rf ]]; then release="$app/../Release/v0.3.0.49/DONGLE_RF_PROBE"; fi
mkdir -p "$release"
if [[ "$role" == grtc-test6-rf && -e "$release/$file" ]] && ! cmp -s "$out/zephyr/zephyr.hex" "$release/$file"; then
    echo "Release exists with different bytes: $release/$file; archive before export" >&2; exit 1
fi
cp "$out/zephyr/zephyr.hex" "$release/$file"
(cd "$release" && sha256sum "$file" > "$file.sha256")
echo "Compile-test only; review board rails, current and flash map. Never use this HEX on keyboard."
echo "Release: $release/$file"
