# v0.1.6: high-speed USB polling / transport rate lab

## v0.1.5 compile evidence (2026-12-07)

Commit 67d4bdb8ed22e53186071a8367d93dbc5cf7a913. The user reported four HEX files: keyboard DK 107K, dongle DK 94K, custom keyboard 94K, USB DK 213K. USB DK .config has CONFIG_UDC_DRIVER=y, CONFIG_USB_DEVICE_STACK_NEXT=y, CONFIG_USBD_MAX_SPEED_HIGH=y, CONFIG_USBD_MAX_SPEED=1 and CONFIG_USBD_HID_SUPPORT=y. USB DK HEX SHA-256: 3b16b4746a3890e6723aa1355c2f514fce7d5152ea25157ee7112c2bc599ecef. Custom ELF contains matrix/filter/HID self-test messages; neither execution nor USB enumeration is demonstrated by this log.

## Separate targets

- usb-dk: preserves v0.1.5 manual F13-F16 lab, requested 1000 us (HS bInterval=4, FS bInterval=1).
- usb-dk-8k: uses rate_main.c and a 125 us devicetree overlay, HS required in the build. HS bInterval=1 (125 us / 8000 poll opportunities per second); FS bInterval=1 (1 ms / 1000). Actual negotiated bus speed depends on the host and link.
- Report remains the 29-byte NKRO format. At 8000 transfers/s the input payload alone would be 232000 bytes/s. This is not a measured throughput or latency claim.
- The rate test is intentionally separate from normal HID. It sends only all-release (zero) reports, continuously while the interface is ready and not suspended. It does not generate key presses. It intentionally does not honor SET_IDLE report suppression; do not ship it as product firmware.
- Two immutable aligned buffers, four-entry HID IN pool, completion-driven refill from one application thread. No 5 ms button delay. No reuse until completion or failed submission. A fault stops new submissions; a missing callback can stall a slot, requiring lab restart. There is no lossless event queue or qualified disconnect recovery.
- Counts accepted submissions, completion callbacks, rejections, in-flight slots, host idle value and a time-normalized callback rate. A configuration/reset/suspend/resume/VBUS change invalidates the affected window. Callback counts can include cancellation/error because the Zephyr callback has no status argument. The diagnostic marks candidate windows, never measured USB PASS. UART log overhead and scheduler jitter may affect rate.

## Build verification

From the existing NCS v3.4.3 toolchain shell:
```bash
bash scripts/test_matrix.sh
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
bash scripts/build.sh usb-dk && bash scripts/build.sh usb-dk-8k
for target in usb_dk usb_dk_8k; do
  echo "=== $target ==="
  grep -E '^CONFIG_(USBD_MAX_SPEED_HIGH|USBD_HID_IN_BUF_COUNT|USBD_HID_SUPPORT)=' "$HOME/nrf54lm20a_build/$target/zephyr/.config"
  grep -n 'in-polling-period-us' "$HOME/nrf54lm20a_build/$target/zephyr/zephyr.dts"
  sha256sum "$HOME/nrf54lm20a_build/$target/zephyr/zephyr.hex"
done
```
The original four outputs remain; new HEX is ~/nrf54lm20a_build/usb_dk_8k/zephyr/zephyr.hex. The default VID/PID=0 blocks USB initialization in both lab targets. The source was reviewed against the ncs-v3.4.3 HID API, class implementation and USB interval macros; v0.1.6 has not been built or executed by the author.

## Runtime validation gate

Use only the official DK, with confirmed power arrangement (self-powered, 100 mA declared bus draw) and authorized lab VID/PID. Supply them via environment NRF54LM20A_USB_VID and NRF54LM20A_USB_PID; a separate authorized PID for each lab variant avoids descriptor-cache ambiguity. No VID/PID is assigned by this release. For the rate test, use a USB host high-speed data port, not only the DK debug USB connector.

Verify actual HS negotiation and endpoint descriptor bInterval=1 with a USB analyzer or host descriptor tool. Capture successful 29-byte interrupt IN transactions, inter-packet intervals, sustained rate and NAKs/errors over a stable interval (e.g. 10 seconds). Compare FS fallback and 1 kHz lab. Host API event rates are not reliable substitutes for USB bus measurements of repeated zero reports. Validate disconnect/reconnect and suspend/resume separately. End-to-end gaming latency additionally needs a physical switch, qualified matrix GPIO, debounce and event path, and actual nRF54LM20A hub. Do not flash these images onto product PCBA.

SDK sources:
- https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/include/zephyr/usb/usb_ch9.h
- https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/include/zephyr/usb/class/usbd_hid.h
- https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/subsys/usb/device_next/class/usbd_hid.c
