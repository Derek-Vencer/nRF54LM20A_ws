# Board support v0.1.1

- Official DK remains the default compile test for both keyboard and dongle.
- `others/nrf54lm20a_kbd` adds the provisional custom keyboard target `nrf54lm20a_kbd/nrf54lm20a/cpuapp`. It deliberately omits DK pinctrl, LEDs, buttons and external peripherals, uses RTT instead of UART, and does not define a flash runner.
- See [matrix pin review](../docs/GPIO_REVIEW.md) for schematic-derived assignments that are NOT yet enabled in Devicetree or application code.
- Custom dongle definition is deferred until its SoC, board schematic and clocks are confirmed.

The custom board is a compile-only candidate. Do not flash either DK or custom images to the product PCBA until the hardware review and build gates pass.
