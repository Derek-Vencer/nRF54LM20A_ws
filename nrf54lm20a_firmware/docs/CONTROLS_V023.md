# v0.2.3 Encoder and consumer-control core

## v0.2.2 build evidence (2026-12-07)

Baseline ba4251f3c2b945fd26d988c33c7df88bc2fd4d8a. User reported all nine HEX outputs: keyboard DK 141K, dongle DK 98K, custom keyboard 128K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K and RF-USB bridge DK 242K. Custom HEX SHA-256: 1605728db47a4a133710431920ea2199cfb1bf54b9f11eb8683c16914a04cb7d. Custom ELF contains the correct v0.2.2 banner and LCD self-test strings. This is compile evidence, not runtime self-test or actual LCD operation.

## Scope

Reviewed the private key-matrix and main-board schematic sheets. There are two rotary encoders with separate phase and matrix push-switch paths, plus media and product-specific function switches. Do not assume both encoders have the same detents, direction or product assignment. No new proprietary schematic or pin map is published in this release.

- Portable independent encoder instances, configurable full-step (four edges) or half-step (two edges), detent state and direction. Gray-code transitions, repeated-state suppression, cancellation of incomplete reversals, invalid diagonal count and resync at a detent. Input adapter must supply coherent AB samples and resync on power changes, input errors or sampling gaps. Does not recover missed complete cycles or guarantee hardware bounce immunity. No QDEC/GPIO/ENC_EN activation, no fixed detent/rotation assignment.
- Separate semantic consumer usage pulse queue. Common Consumer Page (0x0C) actions: previous/next track, play/pause, speaker mute, volume increase/decrease. Speaker mute is not microphone mute. Profile, polling-rate, haptic, quick-access, microphone mute and other local functions are not automatically assigned. Physical buttons must use verified matrix mapping and debounce.
- Sixteen pending pulse slots including any incomplete pulse. Reject newest when full; no silent overwriting. One in-flight action, initial release on a new ready epoch, then press and release completion before the next pulse. Duplicate requested pulses are not coalesced. Old events discarded on link/epoch change; stale completions rejected. Timeout 1000 ms or failed completion enters fault. No automatic retry, no actual release delivery guarantee on link loss. Supervisor must coordinate mode switch releases, quiesce adapters and callbacks, and recover remote state before reinitialization. Queue count and timeout are initial lab design choices, not a latency specification.
- Keep existing keyboard page 0x07, USB NKRO 29-byte report, BLE 8-byte report, ESB 32-byte frame and existing descriptors unchanged. The new usage is semantic only, not a new HID descriptor or on-wire format. Future USB/BLE consumer report IDs/descriptors and authenticated RF transport require separate design and validation. Do not pass consumer usages through the keyboard bitmap or current RF bridge.
- No real I/O, host input, transport adapter or power changes. All nine build targets retained. LCD protocol still pending. No product PCBA flashing.

## Tests

New standalone controls core and self-test compiled and executed with native C11 -Wall -Wextra -Werror -pedantic -O2 and UBSan (-O1 -fsanitize=undefined -fno-sanitize-recover=all), both PASS. Covers startup mid-detent, independent encoders, positive/negative motion, direction inversion, full/half-step, bounce reversal, diagonal transitions, resync, invalid samples, initial release, queue FIFO/full behavior, stale callbacks, disconnect drop, new epoch sync, error, timeout, timestamp wrap and token exhaustion. Tests use synthetic inputs and completions only. Integrated host suite (11 modules) and NCS compilation await user verification. No product mapping or physical latency validation.

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh regression
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'CONTROLS_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

Reference for common Consumer Page usage IDs: USB HID Usage Tables; cross-checked against https://github.com/adafruit/Adafruit_CircuitPython_HID/blob/main/adafruit_hid/consumer_control_code.py . No third-party source copied.
