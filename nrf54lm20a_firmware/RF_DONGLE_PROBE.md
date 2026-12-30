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
