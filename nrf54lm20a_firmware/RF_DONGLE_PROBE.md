# RF v0.3.0.47 preparation ?X Dongle v0.1.0 probe / Test App v0.1.47
Baseline: keyboard v0.3.0.46 (unchanged). This is not the integrated v0.3.0.47 keyboard release.

- Dongle: dedicated provisional nRF54LM20A BSP, 195D:9001, bus-powered FS vendor HID FF61:0071, no GPIO or physical button.
- App: independent RF Dongle Information tab; keyboard 195D:9000 and BLE handling unchanged.
- Start explicitly opens a bounded 30-second ESB PRX window on channel 40 (2440 MHz), 2 Mbps. Stops on expiry, host stop, USB lifecycle change or USB fault.
- Existing rf-ptx-dk lab sender is the matching test source, not yet integrated in keyboard PCBA firmware. Only well-formed all-release lab frames count; no OS keyboard interface or key forwarding, no secure pairing. RX count is not measured PER. RSSI, battery, RF DFU and pairing remain unavailable.
- Compile-test only: schematic/BSP, regulator, crystal, USB declared 100 mA, actual current, flash map and J-Link target require review before Dongle programming. Do not install Dongle HEX on keyboard. No automatic flash.
- Build in NCS v3.4.3 toolchain shell: bash scripts/build_dongle_rf.sh
- Export: Release/v0.3.0.47/DONGLE_RF_PROBE/dongle_v0.1.0_probe.hex and SHA256SUMS.
- App: from tools, py -3.11 -m unittest test_rf_status test_rf_dongle_page; py -3.11 -m PyInstaller --noconfirm --clean --onefile --windowed --hidden-import=hid --collect-submodules winrt nRF54LM20A_Keyboard_Test_v0.1.47.py
- Host test: ten Python codec/transport tests passed; full NCS compilation and actual PCBA testing are pending.
- Next phase: opt-in keyboard RF transport integrated with BLE/mode state, authenticated pairing via app with physical USB provisioning, reconnect/storage, RF keyboard reports and bidirectional configuration. Actual RF channel change/hopping and calibrated diagnostics follow testing.

## v0.1.1 USB enumeration diagnosis
No physical USB enumeration reported after v0.1.0 programming. Cause unconfirmed.
Use USB-only image first: bash scripts/build_dongle_rf.sh usb-only
The USB-only build disables ESB and RADIO, preserves PID 9001, logs each USB init step,
VBUS_READY, RESET, CONFIGURATION and HID readiness. Class triple 00/00/00 matches
the existing working keyboard USB enumeration implementation. No forced attach
without VBUS. Start RF test returns -ENOTSUP on this diagnostic image.
RF build: bash scripts/build_dongle_rf.sh rf (only after USB-only validation).
New outputs are separate versioned HEX and checksum files; no overwrite of v0.1.0.

## v0.1.2 GRTC boot isolation (PCBA diagnostic)
v0.1.1 J-Link snapshots after 1 s and repeated 3 s runs showed stable PC 0x8218,
LR 0x79CD, CFSR/HFSR=0, RTT signature absent. addr2line and disassembly
identify the busy-wait in nrfx_grtc_syscounter_start / SYSCOUNTERH.BUSY.
Confirmed GRTC startup stall; cause of missing clock synchronization still open.
Select CONFIG_NRF_GRTC_TIMER_SOURCE_LFLPRC=y for direct internal low-frequency
RC as a targeted experiment. Keep SYSCOUNTER startup enabled, do not bypass
BUSY/ready checks, do not change the keyboard BSP, regulator or USB PHY clock.
Both builds remain diagnostic System ON only. Build checks effective Kconfig
before exporting. Use usb-only first: bash scripts/build_dongle_rf.sh usb-only
New file dongle_v0.1.2_usb_only.hex plus checksum, existing v0.1.1 retained.
If boot still stalls, collect updated PC/LR, addr2line and GRTC clock registers.
If boot succeeds, external LFXO hardware/configuration remains to be confirmed;
no production timing, power, or RF claims. Re-read _SEGGER_RTT ELF address.
Versioned build directories RF_DONGLE_USB_ONLY_V012 and RF_DONGLE_PROBE_V012 preserve the v0.1.1 ELF for comparisons.

## v0.1.3 USB-only SysTick isolation
v0.1.2 effective configuration selects LFLPRC, but user reports no RTT.
New PC/LR not yet collected, so do not assume the same stall or external oscillator fault.
Build bash scripts/build_dongle_rf.sh systick
USB-only Cortex-M33 SysTick, GRTC timer and ESB disabled. Do not use for production timing, low-power or RF.
USB PID and descriptor unchanged except version. Explicit build verification prevents export if GRTC or ESB is enabled.
New build directory RF_DONGLE_USB_SYSTICK_V013 and dongle_v0.1.3_usb_systick.hex.
Use arm-zephyr-eabi-nm -n <elf> | grep -E '(_SEGGER_RTT|dongle_boot_stage| main)$'
J-Link read dongle_boot_stage: d0610001 main first store; d0610002 after first printk; d0610003 before USB start; d0610004 USB init succeeded; d06100ff USB init failed.
No marker means main() not yet proven (RAM may contain uninitialized or stale data); compare debugger PC and fresh reset.
This does not fix GRTC hardware and is not a replacement for final GRTC/RF validation.
Build fix: v0.1.3 initial build failed in sys/clock.h because SYS_CLOCK_HW_CYCLES_PER_SEC was empty after selecting SysTick. Set 128000000 explicitly, consistent with the observed compiler define NRF_CONFIG_CPU_FREQ_MHZ=128 and board HFPLL. Export checks actual Kconfig. Physical timing remains unverified.

Second build fix: 128 MHz compilation passed, but the linker reported undefined z_sys_clock_lpm_enter in cortex_m_systick.c. Set Zephyr 4.4 SYSTEM_TIMER_LPM_COMPANION_NONE=y and PM=n for this System ON USB diagnostic; do not implement fake low-power hooks. Check effective config before export. Production low-power behavior is not validated.

Third build fix: local SDK Kconfig shows CORTEX_M_SYSTICK selects SYSTEM_TIMER_HAS_LPM_COMPANION_SUPPORT, yet generated configuration omitted support and companion selection. Re-enable tickless kernel, retain PM disabled and NONE selection. Add CMake configure-time assertions for effective Kconfig, before C compilation. This is a candidate dependency fix, not yet proven in NCS v3.4.3.

Fourth build fix: CMake caught TICKLESS_CAPABLE and SYSTEM_TIMER_HAS_LPM_COMPANION_SUPPORT missing even with SysTick configured; upstream nRF54LM20 A/B DTS defines cpuapp_systick disabled. Dedicated systick.overlay enables cpuapp_systick and disables RADIO while retaining the GRTC diagnostic modes' original overlays. CMake now requires DT_HAS_ARM_ARMV8M_SYSTICK_ENABLED before compiling. Exact local NCS DTS and successful build still need validation.

## v0.1.4 Test1 MCU reset and USB enumeration diagnosis
Baseline: 8b2f619 (v0.1.3). Diagnostic-only: no RF, SysTick, FS-only, unchanged USB PHY/DMA configuration and VBUS attach policy; no Keyboard/App changes.
Build: bash scripts/build_dongle_rf.sh systick-test1 (systick is an alias). New separate build directory RF_DONGLE_USB_SYSTICK_V014_TEST1, output dongle_v0.1.4_usb_systick_test1.hex and .sha256; v0.1.3 is not overwritten.
Test1 adds HWINFO, captures reset cause and supported bits at main entry, then clears the sticky cause only after a successful read. It does not request a reset. Clear failure or unsupported bits must not be interpreted as proof of another reset.
USB_DIAG timestamps are kernel uptime in milliseconds, not physical insertion-to-PnP timing. USB HOST_USB_RESET differs from MCU reset. Log INIT_ENTER/RETURN, VBUS_READY, ENABLE_ENTER/RETURN (raw return code), CONFIGURATION, HID_READY and 1-second counter snapshots per boot. The original enable guard and deferred callback behavior remain unchanged; Test1 does not claim to fix the cause of delay.
J-Link: read dongle_boot_stage and dongle_usb_enable_stage (0=no request, 1=usbd_enable in progress, 2=returned). Confirm addresses from the new ELF. Markers are per boot, not retained across power cycles. In a pre-main stall there may be no marker.
Capture 30 seconds of raw RTT from cold insertion with host-side USB PnP timestamps (repeat with debugger disconnected for PnP timing). Compare at least 10 identical insertions and same port. Check RESET reason, ENABLE enter/return gap, HOST_USB_RESET, CONFIGURATION>0, HID_READY=1 and continued state. Do not interpret STALL on DEVICE_QUALIFIER for FS-only as proof of failure.
No automatic flash. NCS compilation and PCBA measurements required before acceptance. Target PnP <=1 s on same PC; all 20 cold boots and 50 unplug/replug tests pass.

## v0.1.4 Test2 WFI bypass A/B diagnostic
Test1 PC=0xC77A maps to CPSIE I immediately following WFI at 0xC778 in arch_cpu_idle; LR maps to idle. Two debugger samples showed only 68 CPU cycles and 68 SysTick cycles difference. This is evidence consistent with stalled idle clock, not proof; debugger halts can affect observations.
Test2 uses Zephyr ARM CPU idle hook z_arm_on_enter_cpu_idle() returning false, without patching SDK, IRQ masks, clock, USB descriptors, DMA, FS, SysTick, tickless, HID or RF. CPU does not enter WFI/WFE through this idle path, so current/power increase: bench-only. Do not ship.
Build: bash scripts/build_dongle_rf.sh systick-test2. Separate directory RF_DONGLE_USB_SYSTICK_V014_TEST2 and output dongle_v0.1.4_usb_systick_test2.hex. Control: systick-test2-control, directory RF_DONGLE_USB_SYSTICK_V014_TEST2_CONTROL, output dongle_v0.1.4_usb_systick_test2_control.hex. Both use 16 KiB RTT upstream buffer and same USB identity (v0.1.4, bcd 0104); distinguish via TEST2 mode in RTT. The control retains WFI, so compare against it to isolate WFI from extra RTT visibility. Test1 paths unchanged.
Hook uses a lock-free relaxed 32-bit counter only, never logs or modifies IRQ state. J-Link symbol dongle_idle_bypass_count may wrap; increasing count demonstrates hook execution. ALIVE and BOOT_RESET snapshots report each second, using kernel uptime. If startup stalls before main, markers may be absent.
Verify real USB insertion-to-PnP with debugger disconnected using same port, then collect RTT. Compare physical elapsed time with ALIVE intervals and control result. No automatic flashing, no GRTC or DMA changes, no changes to Keyboard or Test App. Actual NCS build and PCBA tests are required.

## v0.1.4 Test3: native GRTC clock recovery

Test2 bypass remains the known PCBA baseline. Test3 A (grtc-test3-lfxo) and B
(grtc-test3-lfclk) use native GRTC, normal WFI, tickless kernel, PM off, USB FS
195D:9001, RF off and 16 KiB RTT. They differ in GRTC clock source only.
Check LFXO population before A. Restore Test2 if initialization stalls.
No direct clock register or UICR changes; no bypass of GRTC BUSY synchronization.

If there is no RTT, halt and inspect PC/LR with the matching ELF plus
RAM symbol dongle_grtc_boot_stage: D0630001 EARLY, D0630002 PRE_KERNEL_1,
D0630003 PRE_KERNEL_2 (priority 99), D0630004 main entered. These are init-phase
breadcrumbs, not exact driver entry/exit markers. dongle_boot_stage still tracks
USB setup. Confirm actual init ordering in the final ELF.

Build each profile separately; flash only the intended Dongle PCBA image.
Record plug-to-PnP wall time, RTT uptime, USB config/HID status, fault count,
App Refresh, repeated cold starts, and sustained idle/wakeup before enabling RF.

## v0.1.4 Test3 Fix1: SYSTEM_LFCLK WFI/WFE bypass
Test3 B halted at 0xCD40 just after WFE in arch_cpu_atomic_idle;
LR 0x7DC9 resolves to lfclk_spinwait / z_nrf_clock_control_lf_on.
This is evidence of the LFCLK wait path, not proof of oscillator failure.
Test3 Fix1 (grtc-test3-lfclk-fix1) retains all Test3 B clock and USB
configuration and selects the same ARM idle hook mechanism as Test2.
The hook suppresses WFI/WFE; LFCLK ready criteria, registers, GRTC start,
interrupt restore and SDK are unchanged. It runs before main if invoked
by the clock driver, counting calls in dongle_idle_bypass_count.
This is bench-only, may increase current, and is not a production fix.
Compare with Test3 B and record cold-plug PnP, boot-stage markers, RTT,
and hook counter. If still stalled, halt and symbolicate PC/LR; inspect
the actual SDK LFCLK source condition instead of bypassing readiness.

## v0.1.4 Test3 Fix2: native GRTC with system LFCLK RC
Fix1 has no USB or RTT. Its generated Kconfig selects SYSTEM_LFCLK
for GRTC but K32SRC_XTAL for the clock driver. The actual SDK
lfclk_spinwait() checks a running clock and target type, and may
perform a two-stage RC-to-XTAL transition. Fix2 changes only the
explicit LFCLK provider choice to internal RC while retaining Fix1
idle bypass, native GRTC, USB FS, PM/RF off and 16 KiB RTT.
The SDK derives associated clock accuracy/calibration configuration.
Build: grtc-test3-lfclk-fix2. The build refuses export if RC is not
selected or XTAL is still selected. No hardware register or SDK edits
and no bypass of LFCLK/GRTC readiness. This is an engineering
diagnostic, not a final power or RF clock configuration.
If Fix2 works, next compare normal WFI/WFE with the same RC provider.
If not, use matching ELF and boot/idle counters to locate the wait.

## v0.1.4 Test3 Fix3: system LFCLK RC with normal ARM idle
Fix2 PCBA log confirms native GRTC/SYSTEM_LFCLK/RC, USB HID configured
at kernel uptime 382 ms, one-second ALIVE snapshots through 17002 ms,
stack_error=0 and fault=0. GRTC cycle samples advance at approximately
1 MHz; absolute cycle origin is not the same as kernel uptime.
USB View reports VID/PID 195D:9001, Full Speed, config 1, 2 pipes, D0.
The physical cold-plug-to-PnP time has not yet been independently measured.
Fix3 (grtc-test3-lfclk-fix3) restores normal WFI/WFE only, retaining
Fix2 GRTC/SYSTEM_LFCLK/RC, tickless, PM off, USB FS, RF off and 16 KiB RTT.
The build refuses export with the idle hook active or if RC is not selected.
Expected RTT idle=NORMAL, idle_bypass_count=0. Test unplug/replug without
debugger, then RTT and repeated HID Refresh across suspend/resume.
Retain Fix2 as the rollback image. No SDK, UICR or register changes.

## v0.1.4 Test4: restore bounded ESB PRX after Fix3
Fix3 PCBA log: USB configured at kernel uptime 345 ms, GRTC at ~1 MHz,
ALIVE through 63002 ms, normal idle / bypass_count=0, fault=0 and
stack_error=0. One physical capture, not cold-plug acceptance.
Test4 profile grtc-test4-rf keeps Fix3 clock, USB descriptors, RTT and
normal idle and re-enables standalone ESB with the existing app.overlay
RADIO node. PRX begins only with the existing host Start command.
No new RF protocol, pairing, key forwarding or keyboard firmware.
Existing matching lab PTX uses ACK, so ESB PRX can emit automatic ACKs;
this is not a strictly receive-only RF mode. Use only bench lab peer.
Test USB alone first, then App v0.1.47 Refresh / Start / Refresh / Stop.
RF stage and last rc are in RTT and RAM; compare RF_STATE across start,
timeout, stop and USB suspend. Expected channel 40 / 2440 MHz / 2 Mbps.
Without matching PTX, zero accepted frames is expected and does not prove
RF reception. Retain Fix3 as known USB-only rollback. Actual current and
RF performance still require measurement. No automatic programming.
