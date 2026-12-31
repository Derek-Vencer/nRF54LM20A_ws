Claudia T1 RF engineering update: Keyboard v0.3.0.48 / Dongle v0.1.5 / Test App v0.1.49
Base: 759f165. No production RF pairing/key forwarding; existing keyboard code retained.
Use only matching engineering V2 firmware for the new RF tab. Old app and Test4 build remain available.
Build in the same full JP_WIRELESS NCS v3.4.3 environment:
  export NRF54LM20A_RF_PTX_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_CHANNEL_TEST_ENABLE=1
  export NRF54LM20A_DFU_TEST_VERSION=0.3.0.48
  bash scripts/build.sh JP_WIRELESS
  bash scripts/build_dongle_rf.sh grtc-test5-rf
Keyboard auto-export: Release/v0.3.0.48/JP_WIRELESS (KDF, bootstrap HEX, SHA256SUMS.txt).
Dongle auto-export: Release/v0.3.0.48/DONGLE_RF_PROBE (dongle_v0.1.5_grtc_test5_rf.hex and .sha256).
Do not overwrite a different existing PTX release; archive the earlier file before re-export.
Host:
  py -3.11 -m unittest -v test_rf_dongle_page_v049
  py -3.11 nRF54LM20A_Keyboard_Test_v0.1.49.py
  py -3.11 -m PyInstaller --noconfirm --clean nRF54LM20A_Keyboard_Test_v0.1.49.spec
Connect both PCBA over USB, close settings/DFU windows, confirm current firmware. Click Start TX + RX.
The app releases any keyboard control connection, does not write settings, starts PRX then PTX, and blocks concurrent keyboard control until done. Reconnect keyboard controls afterward.
Start RX only is also available. Stop cancels the pair; independent device time limits remain if USB fails.
Configure both radios with same CH/PHY. Start with CH40 / 2Mbps / ACK / 0dBm; change one setting per test.
Only 0/-4/-8 dBm are offered on keyboard; actual output power support/accuracy pending PCBA validation.
No ACK reports local TX success, not received ACK or physical PER. RX-only / TX-only bitmap counts compare exact sequence IDs with a single sender and fresh synchronized session, not raw air retransmissions.
RSSI not calibrated. Firmware build/PCBA validation required; no change to MPSL scheduling or RF matching.
