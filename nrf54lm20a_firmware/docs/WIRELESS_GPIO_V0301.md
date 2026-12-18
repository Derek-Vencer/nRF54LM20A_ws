# v0.3.0.1 — Wireless input-only PCBA diagnostics

Default JP_WIRELESS remains compile-only. The opt-in bench target requires
both NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1 and NRF54LM20A_USB_TEST_ENABLE=1,
and existing authorized USB VID/PID and reviewed bus-power declaration.
Use the NCS v3.4.3 shell:

~~~sh
bash scripts/test_platform.sh
bash scripts/build.sh JP_WIRELESS
# Generate a dedicated Wireless key once, outside the repo and SDK.
# Set NRF54LM20A_WIRELESS_DFU_SIGN_KEY to its absolute path; retain it.
# NRF54LM20A_DFU_SIGN_KEY must still point to the original Wired key.
NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1 NRF54LM20A_USB_TEST_ENABLE=1 NRF54LM20A_USB_DFU_TEST_ENABLE=1 bash scripts/build.sh JP_WIRELESS
bash scripts/build.sh JP_WIRE
~~~

The opt-in signed image is separate: NRF54LM20A_BUILD_ROOT/JP_WIRELESS_GPIO_DEBUG/usb_dfu/
contains bootstrap_v0.3.0.1.hex and keyboard_v0.3.0.1.kdf. First installation
requires the matching Wireless MCUboot bootstrap, subsequent updates use KDF
with the same dedicated key. Do not cross-flash or overwrite the Wired key.
RawHID FF60:0061 accepts version and DFU commands only; KDF1 protocol/target
remain compatible, signature keys separate the hardware revisions. DFU requires
live USB configuration and stable plus immediate VBUS_DETECT low. Trial metadata
uses a separate ZMS record. Host updater and hardware DFU tests pending.
Verify target board, supply and USB descriptor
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

After both signed builds complete, `bash scripts/export_release.sh both` copies
HEX, KDF and SHA256SUMS.txt to separate JP_WIRE and JP_WIRELESS folders under
../Release/v0.3.0.1. Use the matching SKU folder only.
