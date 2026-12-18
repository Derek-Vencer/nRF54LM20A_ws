# v0.1.3 matrix core

## Status and scope

v0.1.2 compile evidence, 2026-12-07, commit 412898a41814f1c836bbfa6124f62ecf6ebc4e84:
- Three HEX outputs reported (DK keyboard 94K, DK dongle 94K, custom keyboard 82K).
- Custom target: nrf54lm20a_kbd/nrf54lm20a/cpuapp, CONFIG_HWINFO=y, CONFIG_HWINFO_NRF=y, CONFIG_RTT_CONSOLE=y.
- ELF banner: nRF54LM20A %s v0.1.2 - bring-up diagnostics.
- Custom HEX SHA-256: 37c2b3f6c0d63da1ac6772835b34a77cbd5220bef011657858633a72c29c061e.
- No PCBA runtime/RTT log or electrical qualification has been supplied.

v0.1.3 uses a 17 R by 8 S logical matrix from the prior candidate inventory. A 32-byte frame stores eight 17-bit masks. The backend can select either R or S; both orientations produce the same R/S coordinates. No electrical polarity, settling time, GPIO configuration or scan rate is assumed. Each scan uses idle/select/settle/read/idle and only publishes a frame on complete success. Errors retain the previous frame. Raw press/release differences are available; debounce, key mapping and ghost filtering are not implemented.

The keyboard runs the simulated I/O self-test once at application startup, then retains the existing heartbeat. The dongle retains v0.1.2 diagnostics with the new shared version number. The custom board GPIO, UART, USB and RF safety assertions and board configuration are unchanged. No physical matrix backend exists yet.

## Tests

On a Linux host with a C compiler:
```bash
bash scripts/test_matrix.sh
```
Expected: [MATRIX_SELFTEST] PASS (simulated I/O only).
The tests cover an empty matrix, sparse simultaneous keys, both scan orientations, press/release ordering, unchanged frames, 136 logical intersections, select/settle/read/idle failures, invalid sample masks and recovery. The 136 intersections are not a statement of fitted keys or physical NKRO.

From the matching NCS toolchain shell:
```bash
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep MATRIX_SELFTEST
```
Strings only verify that messages are linked, not that the firmware ran. v0.1.3 target builds and hardware validation remain pending.

## Hardware review before enabling physical scanning

Reopen the original key-matrix schematic and module/main-board schematics; confirm revision, diode direction, drive/sense axis and idle level, GPIO pin ownership and NFC handling, pin continuity, and signal settling on the actual PCB. Check SoC revision, SWD, power and boot mapping before programming. Do not flash these provisional images to the product PCBA. The datasheets directory remains local and is excluded from Git by the root .gitignore.
