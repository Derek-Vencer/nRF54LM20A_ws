# v0.2.1 RGB logical channel core (hardware driver pending)

## v0.2.0 compilation evidence (2026-12-07)

Commit 65aaf7e3d2adc29b09ff9a102b8ea35a967e2426. All nine HEX files reported: keyboard DK 121K, dongle DK 98K, custom keyboard 109K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K, RF-USB bridge DK 242K. Custom .config confirms nrf54lm20a_kbd/nrf54lm20a/cpuapp, nrf54lm20a and RTT console. Custom ELF contains the v0.2.0 banner and both MODE_SELFTEST outcome strings. Custom HEX SHA-256: 758aac8b8b9e9427a2eb3163a7d004aa14e7468286a43786a07d35538d0897fc. This is build evidence only. The user's latest verification log contains strings output, not host or target self-test execution output.

## Scope and schematic review

The supplied key matrix schematic V1.2 sheets 3-5 shows two 12x18 LED matrix devices (CHROMA-216) and a 6x18 device (CHROMA-108). A 540-byte logical level frame represents 216 + 216 + 108 single-color intersections; at most 180 three-color groups, not an actual populated RGB LED count. The frame layout is a software convention, not an IC register map.

The two vendor Rev.C datasheets are not available to the assistant in the current accessible project files. Register addresses, PWM resolution, initialization, shutdown/reset polarity/timing, current limits, I2C speed and actual per-LED routing remain unverified. The board uses a shared SDA/SCL/reset net and low-voltage I/O supply in the schematic; address strap interpretation (including a candidate in the reserved I2C range) requires IC-specific verification before any device transaction. See NXP UM10204 Rev.7 section 3.1.12 for the standard reserved-address discussion. No actual address constants, pinmux or register commands are added. No raw hardware files published.

## Core implementation

- Logical RGB colors and explicit bank/SW/CS color routes. Validate all mapping entries and exclusive channel ownership before modifying a frame; invalid input preserves previous frame. Unmapped channels remain zero. Zero-length mapping clears the frame.
- Three software banks with 216, 216, 108 channel levels, each 0..255. Global linear brightness with rounded integer scaling. Brightness is not a current limit or proof of safe LED power. No gamma curve or physical PWM resolution assumed.
- Per-bank dirty mask and read-only bank views. Future hardware backend must track successful transfers and must not treat a failed/partial update as committed. Keep LED bus transactions out of latency-critical matrix and HID code.
- Tests use synthetic channel routes, including a full-capacity fixture, not the real keyboard/side/media LED layout. Full-white values are generated only in RAM. No GPIO, I2C, SPI, reset, LED or power activation.
- Local native C11 and UndefinedBehaviorSanitizer test of the three new RGB source files passed (two successive invocations). Full eight-test integration and NCS target builds await user verification.

## Build

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh regression
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'RGB_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

Keyboard DK and custom keyboard run the new logical RGB self-test at startup. The nine prior targets and SDK version remain unchanged. No flashing or SDK modification.

## Next hardware-driver gate

Obtain both vendor documents privately: CHROMA-108 SPA U1659A Rev.C.pdf and CHROMA-216 SPA U1658A Rev.C.pdf. Review reset and I/O voltage, exact device address encoding and controller support, communication timing, register pages, enable/current/PWM programming, and complete LED route table including unpopulated channels and color ordering. Then implement an explicit verified driver backend, staged current-limited bring-up and asynchronous update scheduling. Do not advance to hardware register programming or product PCBA flashing on this compile-only core. Keep Data_Sheet local.

## Follow-up v0.2.1.1

Both Rev.C documents have now been received and reviewed. The U16 candidate 0x7F in the earlier analysis was incorrect: 7-bit address 0x6F follows from the schematic AD strap and Table 1. See [CHROMA register driver](CHROMA_V0211.md) for the implementation and remaining hardware gates.
