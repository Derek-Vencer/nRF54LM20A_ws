# v0.2.4 Power management policy core

## v0.2.3 compile evidence (2026-12-07)

Baseline 1ddbcdf6e2279cb671a1995a06e351eeb6826f4f. User reported all nine HEX outputs: keyboard DK 148K, dongle DK 98K, custom keyboard 135K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K, RF-USB bridge DK 242K. Custom HEX SHA-256: bf1f14e23d9df3dfd74675f8e626a9cd5d071bcf7fe3cd6fd9fafb2711125592. Custom ELF contains v0.2.3 and controls self-test strings. Compile evidence only; user-side executed host test output and physical tests not provided.

## Scope

Privately reviewed wired main-board power sheets. The wired supply, cable detector and controllable display rail are not evidence of a complete wireless battery/charger circuit. Do not infer a verified external source or allowable current merely from USB data connection or a cable-detect bit. The wireless schematic, battery chemistry/capacity, charger, fuel gauge/ADC, power mux, rail enable levels and wake pin capability require separate review. No raw schematic files or new hardware pin maps published.

- Pure single-owner policy consumes qualified power source (unknown/external/battery), battery class (unknown/normal/low/critical), optional percentage (255 unknown), valid input/activity/held keys, pending work, DFU activity, USB session state, verified wake path and transport sleep readiness. Battery percentage is display data; it never sets voltage thresholds or derives the critical state. Hardware adapter must reject stale data, apply hysteresis/debounce and qualify actual source and battery class.
- Outputs ACTIVE, DIM, SLEEP_CANDIDATE or SHUTDOWN_REQUEST plus idle duration, blocker bits and a logical auxiliary brightness cap. No actual PM entry, power changes, ADC, charger or automatic shutdown. A critical qualified battery-only supply raises a shutdown request even during DFU; supervisor must handle the critical condition and safe update termination, never interpret it as permission to cut power. External or unknown source does not produce that request. Unknown source/battery-only unknown class disables idle sleep and recommends zero auxiliary brightness. Qualified external supply stays ACTIVE in this initial policy.
- Configurable idle thresholds and brightness caps; no product defaults assigned. For planning only, candidate 30 s dim, 300 s sleep eligibility, 10% idle and 25% low-battery caps; not used in firmware except shortened synthetic test timers (100/300 ms). Actual power budgets require hardware measurement. These caps are not electrical limits or automatic writes to CHROMA/LCD.
- Valid battery operation accumulates idle time only during qualified quiet sampling. Held key, user activity, untrusted matrix, outstanding work (including HID/control/radio/flash/display transactions), DFU, USB activity, source/battery class change or long sampling gap resets inactivity. Wake/transport qualification changes also restart the timer. Saturation and modulo-32-bit timing avoid timer wrap assumptions. Wake/transport not qualified permits dim but prevents sleep. Actual sleep must recheck conditions atomically with wake arming and safely quiesce all adapters. This core is not that supervisor or a wake-latency benchmark.
- No changes to existing reports, mode manager, GPIO, SDK settings, or nine build targets. Only synthetic power self-test added to keyboard DK/custom and host suite. Product PCBA flashing remains blocked.

## Validation

New standalone power policy compiled and executed with native C11 (-Wall -Wextra -Werror -pedantic -O2) and UBSan (-O1 -fsanitize=undefined -fno-sanitize-recover=all): both PASS. Tests cover invalid config/input, active/dim/sleep boundary, saturating timer, activity and busy veto, update veto, wake/transport veto, USB and source transitions, low/critical/unknown battery, no threshold inference from display percentage, long sampling gap and uint32 timestamp wrap. Synthetic data only. Full twelve-test suite and nine NCS target builds await user verification.

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh regression
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'POWER_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

Next integration gate: obtain complete wireless power/charger schematic and battery specification; verify source detection, actual charge limits/ADC reference/divider, battery thresholds, rail ordering, matrix wake capability, transport-specific suspend/resume, safe DFU abort and active/idle/sleep current. No system-off or hardware protection logic implemented in this release.
