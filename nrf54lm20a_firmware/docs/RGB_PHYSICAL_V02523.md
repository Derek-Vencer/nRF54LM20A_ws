# v0.2.5.23 — Physical RGB Mapping & Global Wave (bench)

Parent v0.2.5.22: b4d81ed3a56029e315f96b9f45617fc66834fd54 (user compiled on NCS v3.4.3). User approved publishing derived RGB map and a brightness setting range of 0–100% on 2026-12-10. Do not publish signing keys, raw customer PDF/SCH or unrelated private configuration.

## Tracked map
Canonical JSON, CSV, original v1.0 mapping specification, generated C header snapshot and geometric SVG are under data/rgb/. The original spec's 25% recommendation is historical and superseded by this release; the geometry and evidence status are unchanged. JSON SHA-256: 52fcafccc6e7c6b296c9dea39049e5ac2bcf823fef35279684982f5d437f7183. CMake generates the header in the build directory from the tracked JSON and compares with the tracked header. No local RGB JSON path or override needed. Missing/invalid/mismatched mapping fails configure. Regenerate with:
  python3 scripts/gen_rgb_physical_map.py data/rgb/nRF54LM20A_RGB_Physical_Map_v1.0.json data/rgb/rgb_physical_map_data.h

162 active (66/64/32), 110 unique default key triggers, 30 proposed control/encoder bindings disabled by default, 22 other positions without triggers. Excluded U16 group3 SW2/SW4 remain individually diagnosable. No geometry fallback. FX logs map hash prefix. Physical position and trigger validity remain separate; per-position optical verification is pending.

## Effects
Global X=0..4095, Y=0..1318, top view, equal scale. All banks share phase; hue=(x*1536/4095+1536-phase)%1536, moving left-to-right. Smoothstep breathing with one PWM rounding (8-bit hardware). Reactive uses debounced physical press. Ripple uses Euclidean distance, newest bound key, centroid for shared trigger, radius 3 units/ms, width 350, fade after 1200ms, duration 1600ms. Unbound side/logo/control targets participate. E9 legacy wire format accepted but geometry immutable: override R/S temporarily, FF/FF disables trigger until reboot, no rotary virtual R16/S0..3. All bindings/color overrides RAM-only. Legacy E0-E5, FX01 E6-E8 and DFU format/key/boot/storage unchanged; RG01 and FX01 advertise cap 100 (old apps hardcoded to 25 need updating).

## Brightness
Static 1..100% (0/black = E3 Off); FX 0..100%, effective PWM up to 255. GCC remains 4, default 100kHz, explicit 400kHz bench only, 60s effect/static and 15s single/multi timeout, Off/link/fault/DFU protections unchanged. The wider cap does not increase GCC or qualify the LED supply/USB current/thermal budget. Start 5–25%, measure rail current and voltage, then ramp 50/75/100% single color before white; stop if voltage droops, current exceeds reviewed limits, driver faults, or abnormal temperature. No automatic 100% start. 30FPS and warm static <100ms remain targets, not proven performance.

## Build/test
Run bash scripts/test_rgb.sh (synthetic and actual tracked geometry, compare snapshot, test 100% and reject 101%), scripts/test_rgb_build_role.sh, scripts/test_dfu_build_role.sh, python3 scripts/test_dfu_package.py and previous regressions. Retain existing reviewed encoder/keymap/signing key and USB config. Set NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v02523"; unset NRF54LM20A_DFU_TEST_VERSION NRF54LM20A_RGB_PHYSICAL_MAP_JSON; bash scripts/build.sh custom-usb-dfu-debug. Use signed keyboard_v0.2.5.23.kdf on existing MCUboot board, confirm trial only after health checks. Verify 162 positions, RGB, global wave, A/Space/F9/Num Enter reactive/ripple, prior intermittent U16 red, typing/USB latency and current/temperature. Full target build/optical/electrical validation not implied by source changes.

## Test App v0.1.18

Tracked at tools/nRF54LM20A_Keyboard_Test_v0.1.18.py. Use Python 3.11+ with hidapi and Tkinter. Run `python tools/nRF54LM20A_Keyboard_Test_v0.1.18.py --selftest` before using on hardware. App accepts RG01/FX01 caps 25 or 100 and uses reported cap for UI and request validation. The demo simulates old and new cap behavior; above 25% the UI prompts for bench confirmation. The Physical Mapping tab reads the tracked JSON (or identical adjacent JSON when copied separately), verifies SHA-256, shows physical positions and lets the operator select Single LED or Custom/Effect. It does not automatically light LEDs, and it does not certify physical light. Explicit binding geometry fields apply only to older firmware; v23 preserves the immutable map. The original PNG overlay is also tracked under data/rgb/.

Local App selftest and exact map SHA/162+2 geometry check passed; generated header snapshot reproduced byte-for-byte; PWM arithmetic checked for 256 x 101 full-level combinations. NCS target build and firmware host C execution have not been run in the editing environment. Run the listed firmware scripts locally before DFU.
