Claudia T1 Test App v0.1.48 - RF session update
Extract the files into the existing nrf54lm20a_firmware/tools directory.
Keep existing v0.1.47 and its shared dependencies (including rf_status.py).
Firmware: dongle_v0.1.4_grtc_test4_rf.hex unchanged.
Test: py -3.11 -m unittest test_rf_dongle_page_v048 test_rf_status
Run: py -3.11 nRF54LM20A_Keyboard_Test_v0.1.48.py
Build: py -3.11 -m PyInstaller --noconfirm --clean nRF54LM20A_Keyboard_Test_v0.1.48.spec
Expected: same USB HID handle, 500-ms status requests, one start, stop on demand,
host countdown, device status and RX updates. No Windows power policy changes.
Whether polling prevents USB Suspend requires physical testing. Device firmware
30-second timeout and suspend-stop remain unchanged. No matching PTX = RX 0.
