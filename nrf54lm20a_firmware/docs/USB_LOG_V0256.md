# v0.2.5.6 unified Zephyr USB logging and host filters

## Baseline evidence

User supplied v0.2.5.5 live HID console capture dated 2026-12-07, 16:41:57–16:42:17, baseline 54fe67773508db9efbede49938b73bc5a17a9aeb. USB configured HS, HID ready, all-release-only keyboard report submitted/callback 1/1, no rejects. Matrix run=1 rc=0 throughout, frames 1247 to 3055, observed about 180–181 frames per 2 seconds (roughly 90 Hz, about 11 ms between frames including loop scheduling). This is not measured scan-to-host latency. Five observed coordinates: R2/S5 (13 pairs), R2/S4 (2), R3/S4 (3), R4/S4 (6), R5/S4 (4), total 56 raw edges/28 press-release pairs. S4 mask 00010 while R4/S4 held; all-zero final snapshot. Reported debug drop/rej remained 0, sub/cb matched in supplied sample. No actual key names, all-key coverage, debounce, sustained throughput, or other GPIO validation inferred. No v0.2.5.5 HEX checksum supplied. User requested prioritizing full Zephyr log capture and PC module filters before keyboard mapping; preserve matrix code and electrical gates.

## Firmware

- In custom_usb_enum when NRF54LM20A_USB_DEBUG is enabled, add a real auto-start Zephyr LOG_BACKEND_DEFINE backend, using log_output_msg_process with timestamps, module names, severity and LF. CONFIG_LOG_MODE_DEFERRED, LOG_PRINTK, default/max level 4, 16 KiB logger buffer, nonblocking producer and nonblocking RTT drop mode. Existing explicit USB driver levels INF/WRN remain: no global override to DBG because per-transfer logging can generate an endless feedback stream. All messages emitted to the active logger, including native LOG_DBG/INF/WRN/ERR, hexdump and redirected printk, can reach USB; compile-time disabled logs, text outside the logger, fatal/early pre-init output and overloaded buffers are not guaranteed. No raw memory dump/key capture added. USB never called from the backend; formatting/queue only. Panic stops USB backend; RTT remains fallback.
- The tagged application helper uses printk through the same logger, avoiding duplicate USB and RTT manual mirrors. Existing matrix raw/status text retained. Native module nrf54lm20a_debug emits INFO at interface registration and DBG status every 2 seconds. USB logging transport does not generate its own native transfer logs. Application helper formatting limit 255 chars; long native records cap at 1024 bytes, with explicit truncation flags/counters. Queue depth 64 records (~64 KiB payload plus metadata), enqueue K_NO_WAIT, drop current record on overflow. Core logger dropped callback counted separately. USB submit failures discard pending record remainder, sequence advances on attempted packet; readiness epoch changes discard partial record. One aligned transfer buffer held until callback. Callback counts include cancellation and do not prove delivery. Queue contents are bounded and may include earlier complete records; late GUI opening can miss already-sent boot logs. No promises of lossless logging or zero timing impact.
- Same USB VID/PID 195D/9000, bcdDevice 0256, HS/FS fallback and descriptor topology: keyboard 29 bytes/1 ms, debug FF00:0001 64 bytes/4 ms, no Report ID, read-only. No new GPIO or NFC changes, R0/R1 remain excluded, keyboard still release-only. Existing scan timing, scan readback, safety gates and 5 ms main loop unchanged. 4 ms HID interval is not measured throughput.

## HID wire format

Every report 64 bytes (no report ID). Bytes 0..1 magic A5 5A, byte 2 protocol 1, byte 3 flags bit0 START, bit1 END, bit2 TRUNCATED (only on END), bytes 4..5 uint16 LE packet sequence modulo 65536, byte 6 payload length 1..56, byte 7 reserved zero, bytes 8..63 payload then zero padding. Nonfinal fragments are 56 bytes. One contiguous record per START..END, up to 1024 bytes. A missing packet or new START discards incomplete records at the PC; sequence gaps cannot detect records discarded before any packet attempt, so inspect firmware core_drop/drop/trunc/rej counters. Python accepts legacy v0.5 64-byte NUL-padded ASCII lines and optional leading zero report ID; old v0.5 viewer does not support the new binary framing.

## Host UI

tools/python_hid_console_v0.6.py: dynamic module names from Zephyr source prefix or [TAG], unknown untagged printk as PRINTK. Click Show column or select module and press Space, presets All / None / Matrix only / Default; future modules appear automatically. Default hides ALIVE, HID, DEBUG, USB_DEBUG, USB_STATUS, MATRIX status and NRF54LM20A_DEBUG; MATRIX_RAW visible. Always show warnings/errors overrides disabled modules unless unchecked. Native warning/error severity plus tagged diagnostic alarm heuristics (not an exhaustive classifier). Receive counters, hidden/visible retained counts, host queue loss, history evictions, Save All / Save Visible. Both save only retained 10,000 records (not lossless persistent capture); display filtering is local, not a firmware log-level command or reduction in USB traffic. 2048-entry host queue. PC timestamps are receipt/assembly times, not device event latency. No host write or feature report.

## Build and test

From NCS v3.4.3 toolchain shell and current renamed firmware directory:

```bash
export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_MATRIX_TEST_ENABLE=1
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v0256"
bash scripts/check_neutral_names.sh && bash scripts/test_matrix.sh && bash scripts/test_debug.sh && bash scripts/build.sh custom-matrix-debug
```

Use already reviewed board test conditions and preserve v0.2.5.5 recovery image. Matrix test gate must stay zero on unqualified hardware. 100 mA is a descriptor declaration, not current measurement or protection. New HEX in keyboard_custom_matrix_debug/zephyr/zephyr.hex. On Windows use py -m pip install hidapi and py python_hid_console_v0.6.py. Confirm two interfaces, bcdDevice 0256, HS, enable native NRF54LM20A_DEBUG and check a real <dbg> record with module prefix and device timestamp; check actual USB/UDC module logs during connection, MATRIX_RAW press/release, filter toggle, Save All and Save Visible. Inspect counters and sequence warnings. Keep RTT if USB cannot enumerate.

## Verification performed

Portable encoder test (all lengths 1..1024, flags, bounds, padding, sequence wrap) passed strict native C11 and UBSan. Python self-test for legacy/framed decoding, malformed packets, gaps, truncation, filter rules; syntax check passed. Actual C-generated 19-packet 1024-byte record with sequence rollover decoded correctly in Python. Tk smoke test under Xvfb with mock HID enumeration verified module tree and filter presets. Tested source blobs matched the staged Git tree. New Zephyr backend API/config reviewed against NCS v3.4.3 source (log_backend.h, log_output.h, log_output.c, log_core.c, Kconfig.processing/filtering and RTT Kconfig). Actual NCS compilation and Windows USB runtime were not available to assistant; pending user test. No change to production key reports, scan GPIO or USB descriptors except release number.

## Physical follow-up

The user verified actual native Zephyr records but reported that kernel `os` DBG messages filled the capture and displaced all other modules. See [v0.2.5.6.1 hotfix](USB_LOG_HOTFIX_V02561.md) for analysis, targeted source-level fix and acceptance plan. Original configuration is historical and should not be copied into the new lab.
