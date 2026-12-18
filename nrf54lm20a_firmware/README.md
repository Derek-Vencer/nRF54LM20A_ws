# nRF54LM20A tri-mode keyboard

Version: v0.2.5.9 (opt-in physical keyboard and profile/layer diagnostics; not product firmware).

- [Dual encoder lab v0.2.5.8](docs/ENCODER_GPIO_V0258.md): independent A/B edge capture, decoder and USB debug; board pin assignment and target validation required before hardware use.

NCS baseline for compilation: v3.4.3. v0.2.5 all nine DK/custom HEX builds passed in the user's WSL environment. Silicon revision compatibility, dongle SoC and actual product hardware remain unqualified.

## WSL (recommended for this project)

Install the Nordic SDK and matching toolchain separately under ~/ncs. Keep the application repository in a separate workspace (recommended folder: nrf54lm20a_ws/nrf54lm20a_firmware). See [WSL setup](docs/WSL_SETUP.md).

```bash
nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 --shell
cd "$(git rev-parse --show-toplevel)/nrf54lm20a_firmware"
bash scripts/build.sh all
bash scripts/build.sh custom-keyboard
```

The first command builds both DK applications; the second build command exercises the provisional nRF54LM20A keyboard target. Outputs go to ~/nrf54lm20a_build. No SDK download, Git modification or flashing occurs in the build script.

## Scope

- [Naming migration v0.2.5.3](docs/NAMING_V0253.md): all tracked source, paths, logs, descriptors and build identifiers use neutral names. Existing remote URL and historical commits remain unchanged. All thirteen integrated native C11 and UBSan tests passed. Run `bash scripts/check_neutral_names.sh` and `bash scripts/test_matrix.sh` after switching branches.

- Keyboard and dongle include read-only boot diagnostics and heartbeat. Both official DK targets are retained.
- See [v0.1.2 bring-up diagnostics](docs/BRINGUP_V012.md) for validation evidence and hardware gates.
- Custom keyboard target: nrf54lm20a_kbd/nrf54lm20a/cpuapp, RTT console, no active product GPIO pinmux.
- [GPIO review](docs/GPIO_REVIEW.md), [board status](boards/README.md), [bring-up gates](docs/BRINGUP.md), [changelog](docs/CHANGELOG.md).
- [Matrix core v0.1.3](docs/MATRIX_V013.md): host-tested logical scan and raw edge detection with simulated I/O only. Run `bash scripts/test_matrix.sh`.
- [Debounce and key mapping v0.1.4](docs/MATRIX_V014.md): configurable logical filtering and keyboard usage bitmap with synthetic mapping only.
- [USB HID v0.1.5](docs/USB_HID_V015.md): NKRO report encoder and isolated USB DK lab. `bash scripts/build.sh usb-dk` builds the lab app; enumeration requires authorized VID/PID. No product USB activation.
- [USB rate lab v0.1.6](docs/USB_RATE_V016.md): `bash scripts/build.sh usb-dk-8k` builds a separate 125 us HS candidate; original `usb-dk` remains 1000 us. No enumeration without authorized IDs; callback rate is not bus-level validation.
- [BLE HID v0.1.7](docs/BLE_HID_V017.md): `bash scripts/build.sh ble-dk` builds an independent manual advertising and 8-byte HIDS keyboard lab. Product BLE radio stays disabled.
- [RF ESB v0.1.8](docs/RF_ESB_V018.md): `bash scripts/build.sh rf-ptx-dk` and `bash scripts/build.sh rf-prx-dk` build separate bounded 2 Mbps lab tests. No authenticated pairing or input forwarding.
- [Dongle bridge v0.1.9](docs/DONGLE_BRIDGE_V019.md): `bash scripts/build.sh dongle-bridge-dk` adds combined ESB/USB all-release-only transport diagnostics. Real RF keys remain blocked until authenticated pairing and security review.
- [Tri-mode manager v0.2.0](docs/TRIMODE_V020.md): portable single-route state machine and simulated START/SEND/STOP actions. No physical transport switching or GPIO activation. Run `bash scripts/test_matrix.sh` and `bash scripts/build.sh regression` for the host tests and nine build targets.
- [RGB core v0.2.1](docs/RGB_CORE_V021.md): three logical LED banks, explicit color mapping, brightness and changed-bank detection. Logical core retained; actual product LED mapping remains pending.
- [CHROMA register driver v0.2.1.1](docs/CHROMA_V0211.md): Rev.C register serialization, 8-bit PWM, current-limited lab initialization and mock bus tests. Correct U16 7-bit address 0x6F. Real I2C/SDB binding not activated.
- [LCD core v0.2.2](docs/LCD_CORE_V022.md): portable status snapshots, dirty groups, bounded update scheduling and simulated completion handling. Display module host protocol and hardware adapter remain pending.
- [Encoder and media core v0.2.3](docs/CONTROLS_V023.md): independent Gray-code decoder and ordered consumer press/release actions. Product mapping, GPIO, actual consumer descriptors and transport integration remain pending.
- [Power policy v0.2.4](docs/POWER_POLICY_V024.md): configurable idle/brightness policy, sleep veto and qualified critical battery request. No power control or voltage thresholds; wireless power hardware and sleep supervisor remain pending.
- [DFU policy v0.2.5](docs/DFU_POLICY_V025.md): authenticated-manifest admission contract, staged-write accounting, test-boot and trial decision logic. Simulated outcomes only; no crypto, MCUboot activation or update transport. Reference SDK layout reviewed without modifying partitions.
- [Custom USB enumeration lab v0.2.5.1](docs/CUSTOM_USB_ENUM_V0251.md): isolated `bash scripts/build.sh custom-usb-enum` target, FS only, RTT and release-only HID. Default compile-only image cannot enumerate; enable requires reviewed hardware, authorized IDs and power allocation. The original custom keyboard remains USB-disabled. User verified physical FS enumeration with explicit lab parameters in v0.2.5.1.
- [Custom USB HS v0.2.5.2](docs/CUSTOM_USB_HS_V0252.md): fix device class to 00/00/00, keep one HID interface; separate `custom-usb-hs` target with HS/FS configurations and 1000 us polling interval. User verified v0.2.5.3 FS/HS builds and physical HS enumeration with corrected descriptors.
- [USB debug console v0.2.5.4](docs/USB_DEBUG_V0254.md): separate read-only 64-byte vendor HID text channel and Python host console, enabled by `custom-usb-debug`; user verified physical HS dual-interface enumeration and live Windows debug text reception.
- [Matrix GPIO diagnostic v0.2.5.5](docs/MATRIX_GPIO_V0255.md): isolated custom-matrix-debug target, explicit GPIO enable after board review, R2..16/S0..7 raw coordinates and readback checks. R0/R1 excluded; all fourteen native tests passed; user verified five physical coordinates and 56 raw edges.
- [Kernel log flood hotfix v0.2.5.6.1](docs/USB_LOG_HOTFIX_V02561.md): user capture showed 349 kernel DBG records and no other modules; compile kernel at INFO while retaining other module settings, RTT and console v0.6. Target and wire format unchanged; subsequent physical capture contained matrix/debug records without the previous OS flood.
- [Unified USB logging v0.2.5.6](docs/USB_LOG_V0256.md): deferred Zephyr backend plus printk, bounded framed records and Python HID Console v0.6 module filters. Run `bash scripts/test_debug.sh` alongside the matrix suite; use existing custom-matrix-debug target. No GPIO, scan timing or keyboard report changes.
- [Full matrix probe v0.2.5.7](docs/MATRIX_FULL_R_V0257.md): user all-key attempt observed 96 complete coordinate pairs. Optional R0/R1 enable uses volatile NFCT pad configuration and readback; keep default partial mode, no UICR writes, coverage masks for all observed transitions. Physical full-mode verification pending.
- Full physical matrix qualification, actual US key mapping, product USB/BLE/RF adapters and authenticated RF pairing, CHROMA board bus adapter, LCD hardware adapter, physical encoder/media input, battery/PM hardware adapter, verified bootloader/update transport and custom dongle remain to be implemented.
- Raw schematics and restricted vendor datasheets are not committed.
- **Do not flash DK or provisional custom images onto nRF54LM20A PCBA.** Custom board, silicon revision, power, debug wiring and memory map require verification.

Windows users can still use the existing [Windows setup](docs/WINDOWS_SETUP.md) and DK-only script. If installing a separate SDK workspace through SDK Manager, invoke west from that workspace with the absolute application path instead of running west init inside this repository.

Official board porting reference: https://docs.zephyrproject.org/latest/hardware/porting/board_porting.html

- [Profile keymap lab v0.2.5.9](docs/PROFILE_KEYMAP_V0259.md)

- [RawHID API lab v0.2.5.10](docs/RAW_API_V02510.md)

- [Active layer API lab v0.2.5.10.1](docs/LAYER_API_V02510_1.md)

- [Profile and keymap RRAM storage v0.2.5.11](docs/KEYMAP_STORAGE_V02511.md)

- [Keyboard Test API lab v0.2.5.11.1](docs/KEYBOARD_TEST_V02511_1.md)

- [Consumer and display remap v0.2.5.11.2](docs/CONSUMER_REMAP_V02511_2.md)

- [Extended Consumer remap v0.2.5.11.3](docs/CONSUMER_FULL_V02511_3.md)

- [Profile and momentary layer control remap v0.2.5.11.4](docs/PROFILE_CONTROLS_V02511_4.md)

- [Factory rotary defaults v0.2.5.11.5](docs/FACTORY_DEFAULTS_V02511_5.md)

- [SOCD v0.2.5.12](docs/SOCD_V02512.md)

- [Macro engine v0.2.5.13](docs/MACRO_V02513.md)

- [Signed wired USB DFU lab v0.2.5.14](docs/USB_DFU_V02514.md)

- [Bidirectional signed USB DFU v0.2.5.16](docs/USB_DFU_V02516.md)

- [Mod Tap v0.2.5.17](docs/MOD_TAP_V02517.md)

- [Toggle Key v0.2.5.18](docs/TOGGLE_KEY_V02518.md)

- [Static RGB v0.2.5.20](docs/RGB_LIGHTING_V02520.md)

- [Static RGB Fix v0.2.5.20.1 (signed 0.2.5.21)](docs/RGB_STATIC_FIX_V02520_1.md)

- [RGB Brightness Boost 2X v0.2.5.24](docs/RGB_BOOST_V02524.md) (bench; GCC 8, Test App v0.1.19).

- [RGB Persistent Effects and Multi-Ripple v0.2.5.25](docs/RGB_PERSIST_V02525.md) (bench; GCC 16, continuous FX, Test App v0.1.20).

- [RGB boot wave, direction and auto standby v0.2.5.26](docs/RGB_STANDBY_V02526.md) (bench; Test App v0.1.21).

- [RGB Dual-Layer, Keypress Light and Unified Settings v0.2.5.27](docs/RGB_DUAL_V02527.md) (bench; Test App v0.1.22).

- [Independent Keypress Light, DFU temporary pause and Fn+Esc factory reset v0.2.5.28](docs/RGB_INDEPENDENT_V02528.md) (bench; Test App v0.1.23).

- [Per-profile RGB settings v0.2.5.29](docs/RGB_PROFILE_V02529.md) (bench; Test App v0.1.24).

- [Profile Apply persistence and USB resume v0.2.5.30](docs/RGB_RESUME_V02530.md) (bench; Test App v0.1.26).

- [Global NKRO / 6KRO and BIOS Boot Keyboard v0.2.5.31](docs/NKRO_BOOT_V02531.md) (bench; Test App v0.1.27).
