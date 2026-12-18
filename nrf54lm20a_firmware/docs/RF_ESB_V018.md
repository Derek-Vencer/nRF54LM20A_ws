# v0.1.8: independent ESB PTX/PRX DK labs

## v0.1.7 compile evidence (2026-12-07)

Commit 2a9574a22c29f942a794d66004002755460f4f20. Six HEX files: DK keyboard 109K, DK dongle 94K, custom keyboard 97K, USB 1k 213K, USB 8k 214K, BLE DK 527K. BLE .config: BT, BT_HIDS, BT_PERIPHERAL, BT_SMP, BT_SETTINGS and SETTINGS_ZMS enabled, max connections and paired devices 1, name nRF54LM20A BLE Lab. BLE HEX SHA-256: 3399e39cce7922382e7e11c375112e55ad629cde9e58c61379caf4c838cdf6a1. ELF contains BLE self-test strings; no runtime pairing or HID delivery has been demonstrated.

## Scope and decisions

- Two new DK targets: rf-ptx-dk and rf-prx-dk; prior six targets retained. Nordic ESB standalone, DPL, 2 Mbps, CRC16, 0 dBm, channel 40 (2440 MHz), one fixed lab pipe, auto ACK, 600 us retransmit delay, up to 3 retransmissions. The fixed address/channel are lab choices, not a pairing protocol or production RF/regulatory design. No BLE coexistence or 4 Mbps/8 kHz claim.
- 32-byte application frame: version/tag 0xC1, 16-bit little-endian sequence, 29-byte existing NKRO-format payload. Explicit serialization, length/tag/padding checks. No authentication, encryption or replay protection; CRC16 is not security. Never forward these unauthenticated frames into HID.
- PTX sends only all-release reports after manual SW3 release/press. One outstanding payload; 1000 submissions maximum, nominal 10 ms pacing (not measured), ACK/fail/reject/timeout and raw SDK tx_attempts statistics. Flush failed FIFO entry when idle. Abort on submit/timeout/cleanup error.
- PRX listens only after manual SW3 release/press, for 30 seconds; accepts only all-release lab frames, counts accepted/duplicate/old/invalid, sequence gaps and raw RSSI. Main thread drains FIFO; ISR does no logging. No USB, actual matrix or HID injection. End both tests and reset both DKs before another session.
- Sequence gaps estimate missing application sequences between received frames; not exact air PER (cannot observe missing prefix/suffix, FIFO drops or local submit failures, and ACK failure does not prove RX loss). Use matched TX/RX totals and an analyzer for physical RF measurement. The sequence tracker uses half-range ordering and is only for one manually bounded session.
- Portable codec and sequence self-test passed local native C11 and UBSan; full SDK compile and runtime pending. Product radio and BSP guards unchanged.

## Compile

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
bash scripts/build.sh usb-dk && bash scripts/build.sh usb-dk-8k
bash scripts/build.sh ble-dk
bash scripts/build.sh rf-ptx-dk && bash scripts/build.sh rf-prx-dk
```

Outputs: ~/nrf54lm20a_build/rf_ptx_dk/zephyr/zephyr.hex and ~/nrf54lm20a_build/rf_prx_dk/zephyr/zephyr.hex. Verify ESB, ESB_CLOCK_INIT, ESB_MAX_PAYLOAD_LENGTH, board target, and firmware banners. Do not modify SDK or flash product hardware.

## Runtime gate

Use two official nRF54LM20A DKs of verified revisions in a controlled RF lab; confirm local regulatory conditions and antenna/power setup. Start PRX using SW3 first, then PTX within the 30-second RX window. Capture both final UART logs. Compare submitted/ack/fail and accepted sequence totals. Reset both DKs for each independent trial. Measure RF latency, retries, packet loss, coexistence and performance later on real hardware; 2 Mbps is PHY bitrate, not report rate. v0.1.9 will add the dongle-side USB bridge design, but actual input forwarding requires authenticated pairing and product security review. No product PCBA programming is authorized.

References reviewed at SDK v3.4.3:
- https://github.com/nrfconnect/sdk-nrf/tree/v3.4.3/samples/esb/esb_ptx
- https://github.com/nrfconnect/sdk-nrf/tree/v3.4.3/samples/esb/esb_prx
- https://github.com/nrfconnect/sdk-nrf/blob/v3.4.3/include/esb.h
- https://github.com/nrfconnect/sdk-nrf/blob/v3.4.3/subsys/esb/esb.c
