Claudia T1 RF ESB State Machine Recovery and Adaptive Channel Bench
Keyboard v0.3.0.51 / Dongle v0.1.6 (unchanged) / Test App v0.1.52
Base: 266f33d (dev/rf-v0.3.0.50).

Existing NCS v3.4.3 shell, same local private hardware settings and signing keys:
  # First source the existing reviewed local JP_WIRELESS environment.
  # Keep the original signing keys, keymap/encoder and authorized USB IDs/power.
  export NRF54LM20A_WIRELESS_FULL_TEST_ENABLE=1 NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_RGB_TEST_ENABLE=1 NRF54LM20A_WIRELESS_POWER_TEST_ENABLE=1
  export NRF54LM20A_USB_TEST_ENABLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1
  export NRF54LM20A_WIRELESS_CHANNEL_TEST_ENABLE=1 NRF54LM20A_RF_PTX_TEST_ENABLE=1
  export NRF54LM20A_DFU_TEST_VERSION=0.3.0.51
  bash scripts/build.sh JP_WIRELESS

Output: Release/v0.3.0.51/JP_WIRELESS/keyboard_v0.3.0.51.kdf,
        bootstrap_v0.3.0.51.hex and SHA256SUMS.txt.
Retain the validated v0.1.6 Dongle; no Dongle reflash needed.
PowerShell from tools:
  py -3.11 -m unittest -v test_rf_dongle_page_v049 test_rf_dongle_page_v050 test_rf_dongle_page_v051 test_rf_dongle_page_v052
  py -3.11 nRF54LM20A_Keyboard_Test_v0.1.52.py
  py -3.11 -m PyInstaller --noconfirm --clean nRF54LM20A_Keyboard_Test_v0.1.52.spec

Recovery: retain the 25-poll/50 ms bounded idle/flush retry. If IDLE alone is
still EBUSY, and every submitted sequence has a terminal ACK/failure event,
attempt public esb_disable + re-init at most twice per 1000-frame round.
Never re-submit a prior sequence. Flush/write/timeout/timeslot failures are
not candidates for re-init. Abort when USB permission, host lease, deadline
or timeslot health fails. No direct RADIO reset or MPSL changes. Ignore TX
events outside an armed submission. PRC5 op7 LE32 payload: attempts, ok,
failed, next sequence, signed last rc, cumulative re-init ms, revision=1.
PBR4 unchanged. Re-init success means readiness restored, not proof the
next frame is delivered. Target regression and full SDK build remain needed.

Adaptive channel (USB bench): select Sweep = Adaptive channel (USB bench),
ACK and Repeat=1. Both PCBA must be connected by USB. Two independent
1000-frame link probes per channel: 2,10,20,30,40,50,60,70,80 and selected
channel if different. Mark Clean candidate when both complete windows have
RX >=99.9%, ACK >=99.5%, first-attempt candidate >=95%, no busy/re-init or
invalid/duplicate/out-of-range counters. Unknown or partial is not clean.
Keep current unless two measured windows are degraded and a candidate is
not worse on any metric with improvement >=0.1/0.5/5 percentage points in
RX/ACK/first-attempt respectively. Two degraded monitoring windows trigger
a fresh survey (max 3 re-surveys per run). At a switch the existing round
is already terminal; next run confirms PRX new channel first then PTX.
Survey frames are EXTRA and excluded from requested monitor target; CSV
contains phase, survey_id, active channel, quality, and switch-from/to.
Channel map is the latest survey, not a guarantee of future RF quality.
This is active link-probe classification, NOT passive RSSI energy scanning
or identification of Wi-Fi-free frequencies. No autonomous keyboard-only
channel hopping, authenticated over-air negotiation, production pairing,
HID bridge or lossless physical key delivery is implemented in this version.

First: re-run CH40 2 Mbps ACK 0 dBm 10000/50000/100000, then 9-setting sweep
90k. Capture [RF_PTX_REINIT], [RF_PTX_BUSY], [RF_PTX_ERR] RTT and CSV.
Then choose Adaptive starting CH40, 10000 monitor frames, record distance.
Confirm channel map, actual selected channel, RX/ACK and recorded switches.
Repeat BLE BT1..BT4 reconnect, USB/Wireless switching including during RF
test, and DFU/normal keyboard regression. BLE radio-release timing and
re-init SDK behavior have not been measured on PCBA. Real link migration
will require authenticated channel negotiation, retained pending key state,
sequence/ACK delivery and fallback rendezvous on both ends.
