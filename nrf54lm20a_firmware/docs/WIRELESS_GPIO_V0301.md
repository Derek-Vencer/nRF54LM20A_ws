# v0.3.0.1 — Wireless input-only PCBA diagnostics

Default JP_WIRELESS remains compile-only. The opt-in bench target requires
both NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1 and NRF54LM20A_USB_TEST_ENABLE=1,
and existing authorized USB VID/PID and reviewed bus-power declaration.
Use the NCS v3.4.3 shell:

~~~sh
bash scripts/test_platform.sh
bash scripts/build.sh JP_WIRELESS
NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1 NRF54LM20A_USB_TEST_ENABLE=1 bash scripts/build.sh JP_WIRELESS
bash scripts/build.sh JP_WIRE
~~~

The opt-in image is separate: NRF54LM20A_BUILD_ROOT/JP_WIRELESS_GPIO_DEBUG/zephyr/zephyr.hex.
No DFU packaging for this image. Verify target board, supply and USB descriptor
before programming. Bench test with battery isolated and verified stable USB
supply; no charging configuration or PWR_CTRL, DCDC_EN, HUB_RESET, LCD, ENC_EN
or LED outputs are driven by this lab. A charger may have autonomous defaults;
this firmware does not establish charge safety. USB hub must already operate
in hardware; if USB cannot enumerate, observe RTT (input sampling continues).
No radio, matrix, key mapping, I2C, ADC, or LCD protocol is enabled. USB debug
may attach in either switch position while actual USB VBUS is available.
Existing zero-only keyboard HID interface remains, plus read-only vendor HID
debug (FF00:0001); no physical key reports. No change to JP_WIRE behavior.

## Observations

- Poll every >=10 ms; three consistent samples establish a stable value.
- Faulty/unconfigured reads marked '?'; stable validity cleared on failure.
- GPIO status at least every second while running, rate-limited changes.
- SW_STATUS low: WIRELESS request; high with VBUS low: USB request; high
  with VBUS high: OFF_REQUEST. Requests are observation only, no power action.
- TIER1/TIER2 LL=US, LH=EU_RESERVED, HL=JP, HH=UNKNOWN; no keymap selected.
- PG, VBAT_INT, CHG_SENSE, ALARM reported as raw levels; not validated
  charger status or state of charge. Sampled VBAT_INT falling transitions
  are not a complete IRQ/event history.
- Only VBUS_DETECT has a weak internal pull-up; other signals use external
  pulls/straps. Confirm VBUS high without VIN and low with VIN at test points.
- Bit masks in WIRELESS_POWER, bit 0..7: SW, VBUS, TIER1, TIER2, PG,
  VBAT_INT, CHG_SENSE, ALARM. cfg/valid/stable_valid expected FF if all
  readable. ALARM polarity not interpreted.
- Confirm PCBA electrical mapping and levels before connecting a battery.
  Do not infer power/charge/USB entitlement from PG or VBUS alone.

The prior v0.3.0.0 host and both target builds passed. The v0.3.0.1 target
build and physical test remain pending.
