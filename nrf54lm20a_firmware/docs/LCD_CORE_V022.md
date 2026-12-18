# v0.2.2 LCD status synchronization core

## v0.2.1.1 compile evidence (2026-12-07)

Baseline 4c7a158a3bde086f2d98547b6d4071e5a340a743. The user reported nine HEX outputs: keyboard DK 135K, dongle DK 98K, custom keyboard 123K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K and RF-USB bridge DK 242K. Custom HEX SHA-256: 77395dc09134461ef39a9a0fbad2af72507d1e74e046486694cb9b2d2d3cbc92. ELF contains RGB/CHROMA self-test messages and the correct version. This is build evidence only, not runtime self-test or electrical verification.

## Scope

The LCD module design and panel specification have been privately reviewed. The keyboard communicates with a separate display processor. Its host command protocol, timing, power/reset requirements and exact fitted panel are not yet confirmed. Do not send panel register commands directly over the keyboard-side module connection. No vendor documents or restricted hardware details are published in this release.

The portable core handles semantic keyboard status: selected mode (OFF/USB/BLE/RF), connection, battery percentage or unknown, charging, five keyboard lock bits and requested display brightness (0..100). These are proposed internal software fields, not a module packet or confirmed UI capabilities.

- Latest desired snapshot, one in-flight action, separate committed snapshot; merge intermediate status changes. Dirty mask identifies changed fields; actual adapter decides whether partial updates are supported.
- At most one action every 50 ms in a steady ready epoch (20 Hz status-update scheduling limit, not panel refresh rate). First update in a new ready epoch is complete. Unchanged states require no transfer.
- Adapter must confirm module acceptance before committing. Reject stale tokens/epochs; invalidate cache on disconnect/reset; resynchronize latest snapshot after ready. No traffic when not ready.
- A failed or timed-out action (1000 ms), or exhausted token space, faults the core. No automatic retry or hardware reset. A supervisor must quiesce the adapter and any pending callbacks before reinitializing. Single-owner API; no actual thread, bus, DMA, power/reset, backlight or interrupt activation.
- No framebuffer, panel initialization command, image download, display-module firmware or invented SPI/USB packet. Keyboard startup uses only synthetic status values and simulated completions. Product GPIO and all existing hardware guards are unchanged.

50 ms and 1000 ms are initial engineering choices, not vendor protocol requirements. Future display work must run outside the matrix/HID critical path.

## Validation and build

New standalone LCD core/self-test passed native C11 with -Wall -Wextra -Werror -pedantic and UBSan. Tests cover offline/initial update, coalescing, dirty groups, duplicate suppression, invalid values, stale callbacks, link changes, rate limiting, failure, timeout, wrap and token exhaustion. Full ten-test host integration and nine NCS builds are pending user verification.

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh regression
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'LCD_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

## Hardware gate

Obtain the display processor host protocol or authorized firmware/reference implementation. Confirm board/panel matching, connector pin numbering, interface direction/straps, power and signal sequencing, SPI parameters, wake/interrupt handshake, response/status semantics and supported commands. Only then implement a verified board adapter and runtime tests. Do not flash these provisional images to nRF54LM20A PCBA.
