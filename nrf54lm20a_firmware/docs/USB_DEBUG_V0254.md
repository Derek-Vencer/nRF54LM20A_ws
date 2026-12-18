# v0.2.5.4 read-only USB HID debug console

## v0.2.5.3 build and physical HS evidence (2026-12-07)

Baseline 128192a88d751b32eb6a44a48df5eed1f72c6a16. User compiled FS 205K (SHA-256 eb2158c7e09cee682433e26d524f03958687583c61d8146fb88b242e88d4c2f3) and HS 208K (SHA-256 39a3e0b6faa250af6fdb3a623d0742af6ff90820d5e6d8381ace9b4b0e76e413). Enabled VID 195D/PID 9000/100 mA. The user then provided a physical Windows HS capture: configured 01, High speed, device address 2F, one interrupt IN pipe 81, 29 bytes, bInterval 04 (1000 us), device class/subclass/protocol 00/00/00, bcdUSB 0200, bcdDevice 0253, neutral manufacturer/product/interface strings, HID 0111 and report descriptor 57 bytes, 100 mA bus-powered declaration. Prior IAD/subclass warnings absent. This proves HS enumeration at the tested port and descriptor correction, not sustained 1000 reports/s, signal compliance, actual current, keyboard scan or measured latency.

## Requested sequencing change

Establish USB debug log before physical matrix GPIO. Reference host console privately reviewed: 64-byte HID reads, trailing zero padding removed, text display. Do not publish the reference source. Implement a new, compatible style text channel and matching host tool, independent of actual keyboard input.

- New isolated target custom-usb-debug (HS negotiation, FS fallback). Retain old FS/HS single-interface build targets; no GPIO, matrix, radio, LCD, RGB or DFU activation. VID/PID and explicit enable/power contract retained. bcdDevice=0254 for this revision.
- Keyboard interface remains HID page 0x07, 29-byte NKRO report, 1000 us endpoint interval, all-release only. No actual key data.
- Separate vendor-defined top-level HID collection: usage page FF00, usage 0001, 64-byte Input report, no Report ID, interrupt IN only, 4000 us requested interval (HS bInterval 6, FS bInterval 4). No host command, output or feature report. Two interfaces, device class triple 00/00/00; independent class registration and buffers, no IAD. Endpoint address allocated by stack; expect keyboard 81 and debug 82 but verify actual descriptors.
- Each report is one ASCII diagnostic line, newline terminated and zero padded, max 63 chars excluding newline. Longer lines truncated with ~. Nonprintable text normalized to spaces. Queue of 32 reports (2048 payload bytes), no wait for space. Retain bounded preconfiguration messages; they are not guaranteed to reach a user process which opens late. Periodic 2 s status is provided. New explicit nrf54lm20a_usb_debug_printf() producer in thread context; selected boot/USB/HID events mirrored; not a global printk/Zephyr LOG backend. RTT remains available for failures before USB can enumerate. No typed keys, secrets or arbitrary host requests logged.
- Main loop services one debug report at a time only while configured and not suspended; separate aligned buffer remains owned until callback. Drop/count rejected or overflow records; no blocking on host acknowledgement and no retries for old log lines. Callback counts include cancellations in this SDK, not delivery proof. Queue/history may contain older complete diagnostic lines after a reset or reconnect. No assumption of lossless capture. Debug report interval is not keyboard polling interval; the existing 5 ms service loop and initial/idle-only keyboard reports remain unchanged. Future matrix integration must keep debug formatting/sending outside the time-critical path and measure overhead.
- Host Python v0.5 filters 195D:9000 plus FF00:0001 before opening, never opens a keyboard collection. Supports 64-byte reads and optional leading zero Report ID, validates one complete ASCII line, timestamps at PC receipt, bounded GUI queue, clear/save, connect/disconnect. Read-only; no writes or feature commands. Actual Windows HID access and runtime USB validation pending.

## Build

```bash
cd "$(git rev-parse --show-toplevel)/nrf54lm20a_firmware"
export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v0254"
bash scripts/check_neutral_names.sh
bash scripts/test_matrix.sh && bash scripts/build.sh custom-usb-debug
```

HEX: keyboard_custom_usb_debug/zephyr/zephyr.hex under this root. Preserve the working v0.2.5.3 HS image and recovery access. Use the same reviewed board and power conditions; 100 mA remains a declaration, not measured or enforced current. Confirm both interfaces with descriptor capture, then use Windows Python:

```powershell
py -m pip install hidapi
py .\tools\python_hid_console_v0.5.py --self-test
py .\tools\python_hid_console_v0.5.py
```

Open the new debug interface, verify ALIVE/DEBUG every 2 s, optionally change host Caps Lock state and check LED diagnostic if Windows sends it. Check repeated connect/disconnect, USB suspend/resume and reset. USB failures require RTT fallback. Host decoder/device filter self-test and Python syntax check were executed locally; no Windows GUI/HID device test or NCS compile of this revision has been performed by assistant. No matrix GPIO changes.

SDK reviewed at ncs-v3.4.3: include/zephyr/usb/class/usbd_hid.h, subsys/usb/device_next/class/usbd_hid.c, usbd_hid_macros.h, dts/bindings/usb/zephyr,hid-device.yaml, and cmake/modules/dts.cmake. Exact firmware runtime and two-endpoint allocation remain to be tested.

## User physical verification

See MATRIX_GPIO_V0255.md for the v0.2.5.4 Windows descriptor capture and live console reception evidence. Physical HS dual-interface enumeration and reception of periodic status messages passed; no errors or drops were reported in the supplied sample.
