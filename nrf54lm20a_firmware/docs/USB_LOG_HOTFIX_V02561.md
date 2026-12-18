# v0.2.5.6.1 kernel log flood hotfix

Baseline: a0fc870ef374c23d0906eb08b1b8e77f3dfea846 (v0.2.5.6).

## Actual capture (2026-12-07)

User supplied 349 lines from 17:03:31.956 through 17:03:35.923 (host receipt times). All 349 are native Zephyr severity DBG, module os. Function counts: k_sched_lock 260, k_sched_unlock 31, z_impl_k_mutex_unlock 57, z_impl_k_mutex_lock 1. No other module appears in this supplied capture. Approximately 88 records/s received; each line, after removing the host timestamp and accounting for LF, fits in two 56-byte payload fragments. This is about 176 reports/s in the capture, near the existing 5-ms pump's nominal upper bound of 200 reports/s (not a measured limit). Kernel activity includes operations used by logging and USB delivery, so excessive log generation can feed back into logging. Queue/core loss is plausible but not established numerically: the supplied log has no drop statistics. This proves physical native log reception, not complete system log acceptance.

## Source-level cause and correction

Verified against Nordic sdk-zephyr ncs-v3.4.3:
- kernel/init.c: LOG_MODULE_REGISTER(os, CONFIG_KERNEL_LOG_LEVEL).
- kernel/sched.c and kernel/mutex.c: LOG_MODULE_DECLARE(os, CONFIG_KERNEL_LOG_LEVEL); scheduler lock/unlock and mutex operations generate LOG_DBG.
- kernel/Kconfig sets module=KERNEL and sources subsys/logging/Kconfig.template.log_config. That template defines the KERNEL_LOG_LEVEL_INF choice, setting KERNEL_LOG_LEVEL=3; default choice inherits LOG_DEFAULT_LEVEL.
- v0.2.5.6 debug.conf sets LOG_DEFAULT_LEVEL=4 and LOG_MAX_LEVEL=4, with no kernel-specific override. Therefore kernel DBG is enabled by default. The PC filter acts only after the records have used USB bandwidth and logger/queue resources.

Set CONFIG_KERNEL_LOG_LEVEL_INF=y in apps/custom_usb_enum/debug.conf. Kernel DBG is removed before logging allocation, including the observed scheduler and mutex lines; retain kernel INFO/WARN/ERROR. Both USB and RTT observe this source-level change. Other modules retain their previous compile levels, including default/max 4, application native DBG, existing USBD/UDC INFO and HID WARN. LOG_OVERRIDE_LEVEL remains 0. Compile assertions enforce kernel level 3 and no global level override in the USB debug lab.

Do not increase queue depth or endpoint bandwidth simply to carry the OS DBG flood. No USB descriptor, wire protocol, queue sizing, pump, matrix scan, GPIO, NFC, or keyboard report changes. bcdDevice stays 0256 because descriptor/wire behavior is unchanged; firmware text version becomes 0.2.5.6.1. Existing Python v0.6 is compatible. Module filters continue to hide selected status groups by default; use All, or select ALIVE/HID/DEBUG/MATRIX/MATRIX_RAW/NRF54LM20A_DEBUG. No new viewer is required.

## Rebuild and acceptance

From the existing NCS v3.4.3 WSL toolchain shell and renamed firmware folder:

```bash
export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_MATRIX_TEST_ENABLE=1
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v02561"
bash scripts/check_neutral_names.sh && bash scripts/test_matrix.sh && bash scripts/test_debug.sh && bash scripts/build.sh custom-matrix-debug
out="$NRF54LM20A_BUILD_ROOT/keyboard_custom_matrix_debug"
grep -E '^CONFIG_(KERNEL_LOG_LEVEL|KERNEL_LOG_LEVEL_INF|LOG_DEFAULT_LEVEL|LOG_MAX_LEVEL|LOG_OVERRIDE_LEVEL)=' "$out/zephyr/.config"
sha256sum "$out/zephyr/zephyr.hex"
```

Expected KERNEL_LOG_LEVEL_INF=y, KERNEL_LOG_LEVEL=3, LOG_DEFAULT_LEVEL=4, LOG_MAX_LEVEL=4, LOG_OVERRIDE_LEVEL=0. Preserve the prior tested firmware and use the already reviewed hardware/power conditions. Flash only the newly compiled matrix-debug HEX after confirming configuration. In Python v0.6 select All and clear the existing history after reconnect. Verify no new OS DBG scheduler/mutex flood, ALIVE and MATRIX status return, raw test key press/release arrives, native nrf54lm20a_debug DBG arrives, and inspect core_drop/drop/trunc/rej/fault for growth. A hidden module in the PC filter does not reduce firmware traffic. Longer soak and load testing still needed; compile-time disabled kernel DBG cannot be restored merely by selecting OS in the viewer. No new NCS compilation or physical hotfix result was performed by the assistant.
