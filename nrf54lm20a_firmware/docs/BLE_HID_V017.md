# v0.1.7 BLE HID DK lab

## v0.1.6 compile verification (2026-12-07)

Commit 852574fee8cf6c35041b1adb20d2eac4d50c73da. All five HEX files reported: keyboard DK 107K, dongle DK 94K, custom keyboard 94K, USB DK 213K, USB DK 8k 214K.
USB DK: HS enabled, HID IN pool 2, DTS polling 0x3e8 (1000 us), SHA-256 b3907d1becd46c69df21929cb378716db3ef7b115ce0bb6f63fa9a3c546f7f59.
USB DK 8k: HS enabled, HID IN pool 4, DTS polling 0x7d (125 us), SHA-256 8f52d88190c43b2a73194236009491bf67960e8fd4adf9834074a4892e78ac47.
These are compile and configuration checks only, not measured USB throughput.

## Scope

- Separate ble-dk app using Nordic BT_HIDS (HID over GATT foundation) on the official nRF54LM20A DK. Preserves all five prior targets and product board guards.
- Shared logical key bitmap to 8-byte keyboard report: modifier, reserved, six sorted usage slots. ErrorRollOver when more than six nonmodifier usages are set. Report and boot modes use the same format. Five LED status bits via output report. USB keeps its independent 29-byte NKRO report. BLE NKRO and media/Fn layers are deferred; no HOGP qualification claim.
- Host tests of the new encoder and report map bit lengths passed with native C11 and UBSan against the existing key-state ABI. Full integrated NCS and host tests are pending.
- One connection and one stored bond using the DK's ZMS settings partition. Do not automatically overwrite an old bond or force-mount/erase storage. Replacing an old bond needs a separately reviewed unpair action on the dedicated DK and host.
- Manual advertising: release all buttons, press sw3 (the fourth DK button) to open a 60-second connectable window. Same action after disconnect to reconnect. Name: nRF54LM20A BLE Lab. No automatic advertising restart or automatic typing.
- Encrypted GATT permissions and minimum L2 before notifications; Just Works LE Secure Connections (not MITM authenticated). Use in a controlled lab with the intended host. No production security policy, allowlist, multi-host, or passkey-entry flow.
- sw0..sw2 send F13..F15 only after a queued initial all-release report and release-to-arm. Three stable 5 ms button samples; not a matrix scan or latency benchmark. Initial release is queued again after security, protocol, CCC, suspend/resume or connection changes. Notify success means accepted by stack, not proven received. The lab is not a lossless event queue. Connection interval logs are diagnostic only. No shorter-interval mode or RF throughput claim.
- DIS manufacturer is lab-only; assigned PnP ID and real Battery Service are deferred (no fictitious product VID/PID or battery data). Host interoperability may depend on these services. No product PCBA programming.

## Build

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
bash scripts/build.sh usb-dk && bash scripts/build.sh usb-dk-8k
bash scripts/build.sh ble-dk
```

Output: ~/nrf54lm20a_build/ble_dk/zephyr/zephyr.hex. Inspect CONFIG_BT, CONFIG_BT_PERIPHERAL, CONFIG_BT_SMP, CONFIG_BT_HIDS, CONFIG_BT_SETTINGS, CONFIG_SETTINGS_ZMS and board target in .config. No changes to the SDK.

## Runtime gate

Only on a dedicated official DK after checking its memory map and hardware revision. Settings initialization can write DK storage. Check actual advertising, connect, pairing and encryption, CCC subscription, report/boot mode, press/release, LED reports, disconnect/reconnect, bond retention across reset, and suspend/resume. The lab does not erase or recover boards. Do not flash any of these images to nRF54LM20A product PCBA. Actual USB polling, matrix GPIO and wireless qualification remain pending.

SDK references (API and configuration inspected at v3.4.3):
- https://github.com/nrfconnect/sdk-nrf/tree/v3.4.3/samples/bluetooth/peripheral_hids_keyboard
- https://github.com/nrfconnect/sdk-nrf/blob/v3.4.3/include/bluetooth/services/hids.h
- https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/dts/vendor/nordic/nrf54lm20_a_b_cpuapp_partition.dtsi
