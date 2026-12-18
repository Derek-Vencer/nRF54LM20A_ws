# v0.3.0.0 — JP_WIRE / JP_WIRELESS, phase 1

This development branch preserves the existing signed wired keyboard role and
introduces an isolated wireless BSP compile target. It is NOT a functional
tri-mode firmware release. Existing private wired configuration is required
for the signed build; no raw hardware documents or private key material are
included.

## Build (NCS v3.4.3 toolchain shell)

```sh
bash scripts/test_platform.sh
bash scripts/build.sh JP_WIRELESS
# With the existing authorized full keyboard/DFU environment:
bash scripts/build.sh JP_WIRE
```

The output roots are JP_WIRELESS and JP_WIRE within the configured
NRF54LM20A_BUILD_ROOT (default ~/nrf54lm20a_build). Both targets compile USB
debug output ON. JP_WIRELESS has USB activation disabled, so debug reports
cannot be sent over USB in this phase. JP_WIRE retains the original explicit
USB, GPIO, signing and identity authorization requirements. Legacy build
roles remain available.

## Wireless scope and gates

- Disabled, schematic-derived GPIO descriptions only; no driver probing,
  GPIO hogs, rail writes, charger configuration or physical transport starts.
- Pure synthetic policy: US/JP layout codes recognized; EU reserved and HH
  unknown; invalid or unsupported layout fails closed. This is not a
  validated key/LED mapping or a permission to send physical reports.
- Active-low switch and VBUS input interpretation, independent USB presence,
  BLE/RF preference intent, shared boost intent. No runtime debouncer,
  release-report sequencing or real mode switching yet.
- No real BLE/RF report transport, wireless key matrix, LED matrix, LCD
  protocol, charging/fuel-gauge driver or shipping/power-off implementation.
- GPIO electrical flags on disabled nodes are descriptive only; verify
  uncertain timing and polarity before enabling. Keep charging disabled
  while battery documentation/current policy and hardware are qualified.
- Do not flash the JP_WIRELESS compile-only output. A future hardware
  bring-up needs board validation and separate explicit enable gates.

The host test covers synthetic switch, VBUS, layout and shared rail requests.
Shell syntax checked. Host C test and NCS target builds are pending execution
in a working toolchain; no hardware test has been performed.
