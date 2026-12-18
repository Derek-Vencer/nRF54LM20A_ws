# v0.1.4: logical debounce and key mapping

## v0.1.3 verification (user build, 2026-12-07)

Commit ba1ecff50c53cb45f6771777bec6f4a9b268d604. Host MATRIX_SELFTEST PASS; NCS v3.4.3 / Zephyr 4.4.2, three successful builds.

| Target | RRAM (linker FLASH) bytes | RAM bytes | HEX |
|---|---:|---:|---:|
| Keyboard DK | 35856 | 6024 | 99K |
| Dongle DK | 33984 | 6024 | 94K |
| Custom keyboard | 31328 | 6808 | 87K |

Custom HEX SHA-256: b0905eed2e2f17d7eb28b7a5b0fcc66a5be1eb40bf2ba94565afbc8c27ab5864.
The deprecated NRF_PLATFORM_LUMOS warning did not block compilation. ELF strings confirm self-test messages are linked, not that the target has executed them.

## Scope

- Independent timestamp-based debounce at all 136 logical intersections; configurable press/release intervals and maximum sample gap.
- Candidate changes restart the timer; sample gaps restart pending candidates. Invalid input does not advance state. Supply only successful complete matrix frames.
- Test fixture: press 1000 us, release 3000 us, maximum gap 2000 us. These are synthetic test parameters, not qualified product settings. No scan-rate or end-to-end latency claim.
- Unsigned 32-bit microsecond wrap is supported for ordered samples separated by less than half the counter range. Caller must reinitialize after longer or ambiguous interruptions; multiple wraps cannot be inferred from two timestamps.
- Keymap converts a stable matrix frame to a logical 256-bit Keyboard/Keypad usage bitmap. Zero is unassigned; 0x04..0xE7 are accepted numeric values, not all necessarily assigned usages. Duplicate mapped keys merge without releasing a usage while another remains held.
- Test mapping is synthetic, not the nRF54LM20A US layout. Product mapping, media usage page, Fn layers, physical scanning, HID report encoding and transport are not implemented.
- Keyboard boot runs both simulated self-tests; Dongle keeps its existing diagnostics.
- No changes to the SDK, BSP, hardware activation guards, or public repository visibility.

## Validation

The new filter and mapping code passed a local native C11 test and UndefinedBehaviorSanitizer using the v0.1.3 frame ABI. NCS builds and runtime remain to be verified by the user.
```bash
bash scripts/test_matrix.sh
bash scripts/build.sh all && bash scripts/build.sh custom-keyboard
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'MATRIX_SELFTEST|FILTER_SELFTEST'
```

## Hardware references

The user's local Data_Sheet directory contains 13 PDFs, including a newer nRF54LM20A/nRF54LM20B preliminary v0.8 document, CHROMA-108/216 Rev.C, LCD documents, RHUB2-14, and existing schematics and PCB references. A filename inventory is not document content or permission to publish it. Retain local Git exclusions; share missing documents privately for review. Before physical GPIO activation confirm diode polarity, pin ownership, revision and actual US layout; do not program the provisional images onto product PCBA.
