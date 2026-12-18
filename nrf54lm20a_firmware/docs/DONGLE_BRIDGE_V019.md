# v0.1.9 RF-to-USB dongle DK bridge lab

## v0.1.8 compile evidence (2026-12-07)

Baseline 9a1a745fc3a41c722a3d6b20cd44a31fd5b86278. User reported all eight HEX outputs: keyboard DK 111K, dongle DK 94K, custom keyboard 99K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K. Both RF builds select nrf54lm20dk/nrf54lm20a/cpuapp, CONFIG_ESB=y, CONFIG_ESB_CLOCK_INIT=y, payload 32, TX/RX FIFO 8.
PTX SHA-256: 60ec12288ee8a94fd9c486ff87c7984bf71079bac074d3e1efa65b330f3b9c49.
PRX SHA-256: bb8090f1d5667287edf1c47a974e67f049fda3d9c380e016e95b5ab1ab230d15.
ELF strings are linked self-test messages, not runtime RF or self-test results.

## Scope

- New ninth build target dongle-bridge-dk, independent of dongle bring-up. The existing eight targets and product guards remain. No SDK modification. Uses previously compiled device-next HID and ESB APIs in one app; combined resource/clock behavior is not qualified.
- Receives the existing 32-byte PTX all-release frames, 2 Mbps, fixed channel 40, one lab pipe, ACK/CRC16, 0 dBm. Rejects wrong pipe, malformed or nonzero key reports. RF bytes are never copied into the USB report. Instead valid new sequence events request the immutable 29-byte all-release USB report. No remote typing, paired identity, authentication, encryption or replay protection. This is not a product HID forwarding implementation.
- Latest-only pending slot, counts replacement and offline/epoch/age drops. Discard stale pending events and mark link inactive at 100 ms since last new accepted sequence (lab choice). Do not reset the sequence tracker on timeout. Reset both DKs before each trial. Duplicate/old/invalid/nonzero frames do not refresh the link. Not a lossless key-edge queue.
- USB HS/FS configuration, requested 1000 us interval, one application-owned IN buffer, HID pool 2. Supports initial release and host idle request within the finite session. Resets pending on USB epoch change, no reuse while DMA ownership is outstanding. Fault blocks further submissions; missing callback may stall until reset. Callbacks do not carry success status. No 8 kHz or latency guarantee.
- Count accepted RF frames, gaps, blocked frames, drops, RF-triggered USB submissions, initial/idle submissions, callback and submit errors. max_queue_ms is software FIFO-dequeue to stack-acceptance age in milliseconds, not over-air, USB bus or end-to-end latency. The accepted-frame accounting equals submitted + offline_drop + replaced + expired + epoch_drop + pending. Report counts can diverge from actual host delivery.
- Default zero VID/PID prevents USB initialization; receive-only statistics can still be tested. With authorized lab IDs supplied at build time, the lab can enumerate on the official DK; requires verified power (self-powered, 100 mA declared bus draw) and hardware revision. No assigned VID/PID invented.
- Manual SW3 release/press starts one 30-second PRX session. RF stopped after window; pending RF discarded and outstanding USB callback wait bounded to 100 ms. The USB device can remain enumerated until reset/unplug; not a continuous production HID service.
- Native C11 and UBSan test of new bridge state against a byte-equivalent v0.1.8 codec implementation passed. Covers offline drop, sequence wrap, duplicates, old, invalid, nonzero rejection, replacement, submission accounting, USB epoch reset, timeout and timestamp wrap. Full host suite and NCS combined app builds pending user verification.

## Build

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
bash scripts/build.sh usb-dk && bash scripts/build.sh usb-dk-8k
bash scripts/build.sh ble-dk
bash scripts/build.sh rf-ptx-dk && bash scripts/build.sh rf-prx-dk
bash scripts/build.sh dongle-bridge-dk
```

Output: ~/nrf54lm20a_build/dongle_bridge_dk/zephyr/zephyr.hex.
Inspect ESB/USB/HID configurations and DTS polling interval, plus SHA-256. Existing dongle smoke app now includes the bridge self-test only; it does not activate RF/USB.

## Runtime gate

Two official DKs in a controlled RF lab, not product boards. After confirming hardware and authorized VID/PID, enumerate the bridge DK; press its SW3 to start PRX, then press PTX SW3 within the window. Capture both final logs and USB analyzer data. Without IDs, verify RF only. With IDs, compare matched PTX totals, RF accepted frames, USB accepted submissions and successful IN transactions. Repeated zero reports will not appear as new key events in ordinary keyboard testers. Verify disconnect/suspend, timeout, buffer errors and nonzero rejection before any future authenticated real-key transport. Product security, actual matrix, dongle SoC and USB hub are unqualified. Do not flash nRF54LM20A PCBA.
