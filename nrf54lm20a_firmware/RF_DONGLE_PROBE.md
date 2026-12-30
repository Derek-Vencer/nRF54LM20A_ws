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
