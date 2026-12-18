# v0.1.5: USB HID / NKRO lab foundation

## v0.1.4 user build evidence (2026-12-07)

Commit cfa95beed5d5f15818ded41ea5bc49a1cca79bc0. Three HEX files generated: DK keyboard 104K, DK dongle 94K, custom keyboard 92K. Custom ELF includes MATRIX_SELFTEST and FILTER_SELFTEST strings. Custom SHA-256:
e959e94edb2bc27e53a10c1b734b960600ccf8ae372b317c2fcd9d0f88aeac54.
These strings are not execution results. The supplied v0.1.4 log does not include the host self-test invocation or runtime RTT.

## New shared report engine

Uses the existing logical keyboard usage bitmap. Report protocol only, no report ID, no BIOS boot protocol. 29 input bytes: 8 modifier bits E0-E7, 220 numeric usage bits 04-DF, four constant padding bits. One LED output byte with five valid bits. The numeric range includes potentially reserved usages; the actual product keymap must only select defined usages. This is not proof of physical NKRO.

Native C11 and UBSan tests of the new report code against the v0.1.4 key-state ABI passed. Tests cover descriptor bit lengths, 21 nonmodifier usages plus modifiers, empty and all-bit patterns, invalid input and clearing. Full NCS and host suite still need verification on the user's machine.

## Isolated USB device-next DK app

The existing keyboard, dongle and custom-keyboard targets remain compile-only diagnostics with no new hardware activation. A separate usb-dk target uses the NCS v3.4.3 USB device-next API and a 1000 us requested endpoint interval, FS and HS configurations if supported. It uses a single aligned asynchronous input buffer, initial all-release report, manual DK button inputs F13-F16 only, and LED output state. This is a lab candidate, not a lossless event queue or a qualified suspend/disconnect recovery implementation. Polling the buttons every 5 ms with three stable samples is not a latency benchmark. No automatic typing or remote wakeup.

No USB VID/PID has been assigned in the project. Default build deliberately uses zero sentinel IDs and refuses to initialize USB. To enable enumeration on the official DK only, set both NRF54LM20A_USB_VID and NRF54LM20A_USB_PID to authorized nonzero hex values in the environment before building usb-dk. Do not borrow Zephyr or another company's IDs. The lab configuration assumes an independently powered DK (self-powered, 100 mA declared bus draw); verify actual power setup before testing.

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
bash scripts/build.sh usb-dk
```

Output: ~/nrf54lm20a_build/usb_dk/zephyr/zephyr.hex. The default no-ID build is a compilation check only. For enumeration with authorized IDs, first confirm DK setup, use the DK target only, and capture UART and host USB descriptors. Verify configuration, negotiated speed, report length, idle and LED requests, button press/release and disconnect/reconnect. Product USB hub, USB power, SoC revision, SWD and pinout remain unqualified. Do not flash any of these files to nRF54LM20A product PCBA.

Upstream API reference:
https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/samples/subsys/usb/hid-keyboard/src/main.c
https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/include/zephyr/usb/class/usbd_hid.h
