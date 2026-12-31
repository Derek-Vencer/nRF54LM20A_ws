Claudia T1 RF Performance & Sensitivity Diagnostic (engineering only)
Keyboard v0.3.0.49 / Dongle v0.1.6 / Test App v0.1.50
Base: eede5c7 (dev/rf-v0.3.0.48).
 
Build in NCS v3.4.3 with your existing signing-key paths and full wireless test settings:
  export NRF54LM20A_WIRELESS_FULL_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_RGB_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_POWER_TEST_ENABLE=1
  export NRF54LM20A_USB_TEST_ENABLE=1
  export NRF54LM20A_USB_DFU_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_CHANNEL_TEST_ENABLE=1
  export NRF54LM20A_RF_PTX_TEST_ENABLE=1
  export NRF54LM20A_DFU_TEST_VERSION=0.3.0.49
  # Keep your existing NRF54LM20A_DFU_SIGN_KEY and
  # NRF54LM20A_WIRELESS_DFU_SIGN_KEY environment values. Never publish keys.
  bash scripts/build.sh JP_WIRELESS
  bash scripts/build_dongle_rf.sh grtc-test6-rf
 
Keyboard: Release/v0.3.0.49/JP_WIRELESS/keyboard_v0.3.0.49.kdf
          Release/v0.3.0.49/JP_WIRELESS/bootstrap_v0.3.0.49.hex
          Release/v0.3.0.49/JP_WIRELESS/SHA256SUMS.txt
Dongle:   Release/v0.3.0.49/DONGLE_RF_PROBE/dongle_v0.1.6_grtc_test6_rf.hex
          and .sha256. Different existing files are not overwritten.
 
In Windows PowerShell, from nrf54lm20a_firmware/tools:
  py -3.11 -m unittest -v test_rf_dongle_page_v049 test_rf_dongle_page_v050
  py -3.11 nRF54LM20A_Keyboard_Test_v0.1.50.py
  py -3.11 -m PyInstaller --noconfirm --clean nRF54LM20A_Keyboard_Test_v0.1.50.spec
 
Connect real keyboard and Dongle PCBA over USB. Close other tools using raw HID.
Start RF test in RF Dongle Information. Match v0.3.0.49 and v0.1.6 extensions;
paired Start will check capabilities before starting either radio.
Baseline: CH40, 2 Mbps, ACK, requested 0 dBm, 1000 frames.
Repeat at measured distance, same orientation, then change one setting at a time.
Power sweep -8/-4/0 dBm requested; channel sweep 2/40/80; combination 9 settings.
1000/10000/100000 frames PER SETTING. Each round is 1000 distinct IDs; application
starts PRX then PTX automatically, waits for terminal state, stops PRX and reads
both bitmaps and extended statistics. A partial/failed round stops the series.
PTX 2.5 s host lease, 20 s active limit; PRX 30 s finite window unchanged.
Long runs need an awake PC and stable USB power. Stop TX + RX at any time.
CSV is saved manually after the series, including partial/error records; error
rows without reliable terminal snapshots have blank measurement fields.
CSV includes series ID, distance (entered manually), settings, counts, elapsed,
raw histogram, unique RX delivery and missing rate, ACK success/failure,
bitmap comparison, timeouts, raw RSSI statistics and complete/partial status.
Only completed coherent rounds contribute to setting totals.
 
PTH3: RPT2 op5, 32B: tag4, success bins 5*LE16 (raw 1/2/3/4/other),
failure bins 5*LE16, elapsed_ms LE32, revision=1 LE32.
RFD3: RFQ2 op4, 32B: tag4, n LE32, min/max/sum signed LE32,
sum_squares LE32, elapsed_ms LE32, revision=1 LE32.
PTD2/PTS2/RDS2/bitmaps remain unchanged. Older apps can use the previous protocol.
Raw RSSI is the ESB payload field on the first application acceptance of each
unique sequence. Mean and population SD are descriptive, not calibrated dBm.
No received samples = unavailable (not zero RSSI).
ACK raw attempt=1 is first-attempt candidate; extra raw attempts subtract
terminal completions only when all raw values are 1..4. Verify event semantics
against the actual NCS v3.4.3 implementation/PCBA before final KPI validation.
No ACK: local TX completion, not radio ACK; no ACK-rate metrics.
Missing unique frames / submitted is application delivery loss, NOT physical
on-air PER. Requested/configured TX output is not measured power. Dongle ACK
power remains configured 0 dBm. ACK RSSI and RADIO register readback are not
implemented (MPSL owns keyboard RADIO); no claim of absolute dBm sensitivity
without calibrated RF generator/attenuator or conducted RF measurements.
No changes to normal keyboard functionality, pairing, RGB, USB, BLE, DFU
architecture, MPSL radio scheduling, antenna matching or GRTC/RC/normal idle.
Engineering RF only; not production keyboard forwarding or pairing.
