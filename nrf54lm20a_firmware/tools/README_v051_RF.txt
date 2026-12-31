Claudia T1 RF ESB Stability Fix & Performance Diagnostic Enhancement
Keyboard v0.3.0.50 / unchanged Dongle v0.1.6 / Test App v0.1.51
Base: 1c67beb (dev/rf-v0.3.0.49). Engineering USB-only PTX.
 
Build in your existing NCS v3.4.3 full JP_WIRELESS environment:
  export NRF54LM20A_WIRELESS_FULL_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_RGB_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_POWER_TEST_ENABLE=1
  export NRF54LM20A_USB_TEST_ENABLE=1
  export NRF54LM20A_USB_DFU_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_CHANNEL_TEST_ENABLE=1
  export NRF54LM20A_RF_PTX_TEST_ENABLE=1
  export NRF54LM20A_DFU_TEST_VERSION=0.3.0.50
  # Retain the existing private signing-key environment paths.
  bash scripts/build.sh JP_WIRELESS
 
Output: Release/v0.3.0.50/JP_WIRELESS/keyboard_v0.3.0.50.kdf
        Release/v0.3.0.50/JP_WIRELESS/bootstrap_v0.3.0.50.hex
        Release/v0.3.0.50/JP_WIRELESS/SHA256SUMS.txt
Reuse already validated Dongle v0.1.6 from Release/v0.3.0.49/DONGLE_RF_PROBE.
Do not reflash or modify the Dongle for this test.
 
PowerShell from tools:
  py -3.11 -m unittest -v test_rf_dongle_page_v049 test_rf_dongle_page_v050 test_rf_dongle_page_v051
  py -3.11 nRF54LM20A_Keyboard_Test_v0.1.51.py
  py -3.11 -m PyInstaller --noconfirm --clean nRF54LM20A_Keyboard_Test_v0.1.51.spec
 
New RPT2 op6 (PBR4) 32 bytes: 4-byte tag, seven LE32 fields:
busy episodes, recovered, failed, idle busy, flush busy, write busy, failure site.
Sites: 0 none, 1 init/configure, 2 idle gate, 3 encode, 4 write, 5 wait event,
6 event error, 7 flush, 8 deadline, 9 cancel. The PTS2 rc is authoritative.
PTX busy recovery applies only to idle gate and FIFO flush after TX_FAILED.
Up to 25 one-ms waits (50 ms elapsed cap, cancellation/lease/deadline checked).
Write EBUSY is logged and the round stops: no resubmission with uncertain FIFO
ownership. No raw RADIO register access, no MPSL change, no forced reset.
Existing per-sequence submission/event tracking and PTH3/RFD3 retained.
RTT: [RF_PTX_BUSY], [RF_PTX_ERR], [RF_PTX_BUSY_FINAL].
Actual site causing v0.3.0.49 EBUSY is still unknown; verify on target.
 
App preflights PBR4 before starting either radio; v0.3.0.49 cannot use v0.1.51
paired test. Legacy apps remain compatible with the old protocol.
Frames/setting: 1k, 10k, 50k, 100k; Repeat full sweep: 1,2,3,5,10.
Each independently bounded round is 1000 frames; fixed 20 s PTX active
deadline, 2.5 s host lease, 30 s PRX window unchanged.
Sweep results displays the last series and totals across cycles; valid RF
metrics only pool coherent complete rounds. Busy counters include coherent
partial rounds. Export CSV retains all current app session records.
A partial/error round stops the series; no automatic restart on ambiguous
USB or payload submission errors. No-ACK metrics are local success only.
 
First test CH40, 2 Mbps, ACK, 0 dBm, 1000 frames. Repeat at fixed measured
distance, then 10000/50000/100000; compare CH2/40/80 and TX power settings.
Keep Windows awake; close other HID readers. Report CSV and keyboard RTT
if a test ends early. RSSI raw not calibrated; output power is configured,
not measured. No changes to Dongle, USB PnP, regular keyboard/BLE/RGB/DFU.
