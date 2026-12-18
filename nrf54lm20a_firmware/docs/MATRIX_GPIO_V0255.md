# v0.2.5.5 matrix GPIO bench diagnostics

## Baseline: physical USB debug verified

The user reported on 2026-12-07 that v0.2.5.4 (041df9afd84fcaec71fd2907993219b49e681cba) enumerated at USB High-Speed, configuration 01, bcdDevice 0254, VID 195D/PID 9000, device class 00/00/00, 100 mA declared bus power, two HID interfaces, total configuration length 0x003B. Interface 0 is NKRO (57-byte report descriptor, IN 81, 29-byte MPS, bInterval 04 = 1 ms); interface 1 is debug (21-byte report descriptor, IN 82, 64-byte MPS, bInterval 06 = 4 ms). The Windows Python console opened FF00:0001 and received three successive 2 s status groups at 16:31:29/31/33, firmware uptime 96056/98056/100056 ms, config 1, speed HS, keyboard ready 1, sub/cb 1/1, rej 0, led 00; debug submitted/callback counts 153/153, 156/156, 159/159, drop/rej 0. q=2 is a snapshot before sending queued status lines, not a fault. This demonstrates real host debug text reception and two endpoints, not sustained lossless transport, 1 kHz reports, measured latency or actual current. No user build checksum or executed host suite for v0.2.5.4 was supplied in this capture.

## Scope and electrical assumptions

Dedicated custom-matrix-debug target, based on the proven dual-interface HS/FS USB app. Keep 195D:9000, 29-byte keyboard release-only report at 1000 us and 64-byte read-only vendor debug report at 4000 us. bcdDevice=0255; matrix lab product string nRF54LM20A USB Matrix Lab. Python console v0.5 unchanged. No actual HID key mapping, debounce, radio, DFU, RGB or LCD activation. Original base board and other build targets retain disabled GPIO guards.

Review the wired USB main-board schematic V1.1 sheet 4 and US key matrix schematic V1.2 sheet 2, including the BAW56T common-anode diode connections (common anode on R; cathodes via switches to S). See GPIO_REVIEW.md. Candidate scan direction: S0..7 on P2.01..08, open-drain sink one at a time, otherwise released with pull-up; R2..16 on documented P1 pins, input pull-up and low means pressed. R0/R1 on NFC-capable pins P1.01/P1.02 are NOT configured or read as keys. The initial active 15 x 8 = 120 matrix coordinates are not 120 fitted keys. No UICR edit, NFC reconfiguration, GPIO interrupt or other pin assignment. The target enables only gpio1/gpio2, polling-only GPIO driver; actual I/O is disabled by default and requires NRF54LM20A_MATRIX_TEST_ENABLE=1 in addition to the USB test gate.

Before enabling, verify actual board revision, the 1.9 V supply, all selected net continuity, no external conflicting drivers, diode direction and forward voltage versus GPIO input low threshold, and pin ownership. Use a current-limited fixture, no typing of private text. An idle readback cannot detect a short to VDD before sinking; do not treat software checks as electrical protection. Preserve working USB image/recovery access. If the readback fails, inspect scope/voltage and routing; do not bypass the checks or enable R0/R1 until qualified.

## Operation

The portable probe adapter uses the existing matrix_scan core: release all S, wait 50 us, check all allowed R/S high; select exactly one S low, wait 50 us, read both ports and confirm only the selected S is low; normalize allowed R bits; release and validate idle. A complete frame includes 17 waits (850 us nominal busy wait plus overhead); main loop starts frames no more often than every 10 ms. Real period and electrical settling are not measured. Do not use this for gaming latency measurements. Scan only while USB is configured, ready, enabled, not suspended and not faulted. On an observed USB state/epoch change or loss, release and disconnect matrix pins, reset baseline; restart only when active. Errors latch until reset and attempt best-effort release/disconnect. Failed cleanup is not proof of safe pins; power off the fixture if necessary. Failed frame never publishes. No physical short detection guarantee.

Log raw coordinate changes only during explicit bench test; bounce can cause repeated edges. No text or keyboard reports emitted, no production key logging. Up to eight edge log lines per scan; extra changes counted as omitted. Queue overflow is separately counted by DEBUG drop. Every 2 s print state and complete eight S masks (bit r = Rr); snapshot valid only after successful frame. These diagnostics are not a lossless event history. Fault R/S values may show the last recovery idle sample. The existing 5 ms USB service loop and initial/idle release-only report remain; actual 1000/8000 Hz keyboard performance not validated.

## Tests

New portable matrix_probe implementation and mock tests checked all 120 allowed coordinates, full matrix, excluded R0/R1, 17 write and 17 read fault injections, stuck-low and stuck-high readback, no simultaneous driven strobes, preserved output on errors. All fourteen integrated host tests actually passed in strict C11 and UBSan using the matched portable sources. GPIO adapter and target-specific NCS compile and physical matrix validation pending; do not claim electrical validation.

## Build

```bash
export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v0255"
# Set only after the above board/pin/power review.
export NRF54LM20A_MATRIX_TEST_ENABLE=1
bash scripts/check_neutral_names.sh && bash scripts/test_matrix.sh && bash scripts/build.sh custom-matrix-debug
```

Output keyboard_custom_matrix_debug/zephyr/zephyr.hex. Verify config, explicit enable and checksum. If not qualified, build with MATRIX_TEST_ENABLE=0; pins remain unconfigured in application. Actual power budget and programming map remain the user's reviewed lab settings. Expected messages after USB config:

```text
[MATRIX] RUN R2..16 S0..7 RAW period=10ms
[MATRIX_RAW] PRESS R4 S2
[MATRIX_RAW] RELEASE R4 S2
[MATRIX] run=1 rc=0 frames=... edges=...
[MATRIX] S=00000,00000,00000,00000,00000,00000,00000,00000
```

Test one known switch at a time and compare schematic coordinates, then two simultaneous switches. Check all released snapshot, no unexpected edges, no faults and debug drops. Capture actual log, not just enumeration. If R0/R1 switch is pressed, missing events are expected. The next phase is qualifying the remaining pins and mapping/debounce before forwarding real NKRO data; do not infer that this partial probe is a functional keyboard.
