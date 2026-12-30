# RF v0.3.0.47 preparation �X Dongle v0.1.0 probe / Test App v0.1.47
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
