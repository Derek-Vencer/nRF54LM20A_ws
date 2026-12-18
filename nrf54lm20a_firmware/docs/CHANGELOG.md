# Changelog

## v0.2.5.20.1 - Static RGB Fix (signed 0.2.5.21)
- Preserve working RG01 single LED/mapping diagnostics. Rework Static into sparse per-bank PWM prepare, SSD enable, delayed Update and complete post-Update register verification. Add 1/2/4/8/16-position raw PWM diagnostics and stage/error logs. Keep GCC 4, 25% full Static cap, tracked overlay, existing storage and KDF1/MCUboot compatibility. Physical Static acceptance pending.

## v0.2.5.20
- Add bounded static RGB frames, independent bank or full-board selection, 162 populated triplets, 1-25 percent PWM at GCC 4, all selected banks prepared/read back before activation, 60-second static timeout, explicit Off and RS01 capability. Keep RG01 single-pixel diagnostics and tracked overlay. Host mapping scan reuses the verified pixel protocol. Target and electrical validation pending.

## v0.2.5.19
- Low-current RGB bring-up: CHROMA 216/108 I2C register plans, candidate address probe, shared SDB safety, one pixel with readback, 15-second timeout and explicit off. Signed keyboard DFU builds automatically include the tracked RGB overlay; no manual private RGB overlay is needed. RGB can be disabled explicitly; non-DFU roles remain unchanged. No changes to persistent formats, signed DFU or normal keyboard role; target and electrical tests pending.

## v0.2.5.18
- Add persistent Toggle Key overlay (128 bindings), rising-edge latch, merged HID ownership, runtime Release All, conflicts with Mod Tap/SOCD, TG01 capability. Keep KMP/MT/macro formats and MCUboot upgrade/downgrade. Target build and bench tests pending.

## v0.2.5.17
- Add optional Mod Tap two-keycode behavior with independent Click/Hold codes, configurable time and interrupt behavior, 128 overlay slots, verified persistent settings and reset. Keep existing KMP1/2/3 formats, USB descriptors and signed bidirectional DFU. Target validation pending.

## v0.2.5.16
- Opt-in bidirectional signed USB DFU (upgrade/downgrade) with 0.2.5.14 compatibility floor, same-version rejection and DF status bit 6. Keep signatures, trial/confirm/revert, storage format and boot layout. Reject lab builds with MCUboot downgrade prevention enabled. Target and physical downgrade validation pending.

## v0.2.5.14
- Add opt-in signed USB RawHID DFU lab, MCUboot offset-swap sysbuild, signed manifest and staged image SHA-256 verification, explicit trial/confirm/revert and private signing-key workflow. Preserve legacy direct-boot target and keymap/SOCD/macro storage. Target build and PCBA migration require validation.

## v0.2.5.13
- Add ten persistent 180-step macros, physical trigger actions, nonblocking keyboard/Consumer playback, transactional A0..A5 API, generation-based logical factory reset. Preserve legacy KMP1/KMP2 reads and existing storage partition, descriptors, SOCD, profile and encoder paths. Target validation pending.

## v0.2.5.12
- Add 120 configurable SOCD groups, five modes and B2/B3/B4 RawHID operations, press-time context, debounced last-input arbitration and suppression before NKRO packing. Add optional atomic KMP2 snapshot with legacy KMP1 read/write for cleared tables. Factory reset clears SOCD. Existing private defaults, USB descriptors, matrix and encoder behavior unchanged. Target/hardware validation pending.

## v0.2.5.11.5
- Permit supported nonzero rotary actions in the private factory map. Validate virtual defaults on boot and factory reset via the same helper. Preserve existing user records and USB/API/storage formats. Add rotary-default validator coverage. Product-specific defaults remain private; build with the updated local header. Target tests pending.

## v0.2.5.11.4
- Add native direct Profile 1/2/3 remap (3001/3002/3003), retain Profile Cycle 3000 and momentary Fn 2001/Fn_1 2002; advertise PC01, save actual profile changes only, report physical layer transitions, add host coverage. No descriptor or storage schema changes. Physical key and target tests pending.

## v0.2.5.11.3
- Extend Consumer remap from eight to 28 actions (QMK Consumer set plus explicit Internet Browser launch), for physical keys and rotary directions. Widen only runtime Consumer mask to 32 bits. Preserve 16-bit HID array, API/storage encoding, descriptor and private factory defaults. Advertise CM01 while retaining CC01. Add multi-byte usage, arbitration and storage/API tests. Target/OS validation pending.

## v0.2.5.11.2
- Extend native consumer remap with display brightness increment/decrement, use a single 16-bit Consumer Control array (ID 2, 3 bytes including ID), share usage table with rotary pulses, advertise CC01 in profile GET. Existing keymap/storage format and other HID interfaces unchanged; bcdDevice 0261. Target/OS validation pending.

## v0.2.5.11.1
- Add opt-in encoder rotation remap and physical test snapshot API; existing storage record, physical map and USB descriptors unchanged. Reduce flash driver log level. Target/PCBA validation pending.

## v0.2.5.11
- Add opt-in wired RRAM ZMS keymap storage (all nine maps and active profile in one CRC-checked versioned snapshot), idle deferred saves with verified readback, bounded retries, and explicit keymap factory reset. Preserve RAM-only layer override. Existing private defaults unchanged. Lower UDC driver INFO to WARN. Dedicated target and storage selftest; target build/power-cycle tests pending.

## v0.2.5.10.1
- Add RAM-only active layer test override and independent FA 61 / FA 69 commands; preserve existing FA 68 profile readback and physical Fn in Auto. Clear override on keymap reset/link epoch. No persistent storage or descriptor changes. Target compile and bench tests pending.

## v0.2.5.10

- Add explicit bidirectional FF60 RawHID API lab, version/profile/keymap commands and live layer status extension; RAM-only, existing debug HID preserved. Target build and physical tests pending.

## v0.2.5.9
- Add independent 3 x 3 profile/layer keymap engine, momentary layer actions, transparent fallback and latched held actions; RAM only.
- Explicit custom-keymap-debug target accepts a private board map and existing encoder overlay. Reuse debounce, send NKRO and consumer HID reports with IDs; preserve debug interface and release-only older targets.
- Record 123 observed coordinates in previous matrix regression; one additional schematic position awaits physical validation. Proprietary keymap not committed; local functions and rotary assignments remain diagnostic. Source/target compile and hardware acceptance pending.

## v0.2.5.8
- Record 123 unique observed matrix positions with paired press/release coverage across user captures, including both encoder push switches. Not proof of fitted-key completeness or HID mapping. User debug drop=47 unchanged in the supplied intervals.
- Add gated dual-encoder GPIO lab and separate custom-encoder-debug target. Private schematic pin/enable review completed; reviewed overlay supplied separately, with detent and direction calibration still required. No proprietary pin values committed. Both-edge callbacks, independent Gray-code decoders, bounded diagnostic event queue and per-encoder IRQ/step/error counters; direction labels are configurable conventions until calibrated. No consumer report transmission.
- Preserve matrix scan algorithm, raw coverage, debug wire protocol and release-only USB keyboard; bcdDevice 0258. NCS target compilation and physical tests pending.

## v0.2.5.7
- Record user all-key scan attempt after log flood hotfix: 96 distinct coordinates with matched press/release, no R0/R1 events as expected for partial scan; debug drop=47 constant, reject=0. Other unobserved special positions remain unqualified.
- Add explicit full R mode (NRF54LM20A_MATRIX_FULL_R=1), runtime NFCT PADCONFIG via pinned Nordic HAL, readback before R0/R1 GPIO use; partial mode remains default. No UICR/RRAM writes, no NFC driver activation.
- Add cumulative per-S press/release coverage masks independent of edge log budget, retain scan polarity/settling, USB logging protocol, kernel INFO fix and release-only keyboard. USB lab bcdDevice=0257.
- Fourteen native host tests passed with C11 and UBSan, including partial 120 and full 136 mock coordinates, I/O failure tests; updated portable probe/test blobs matched. NCS full-mode build and physical NFC pad/GPIO verification pending.

## v0.2.5.6.1
- Record user physical v0.2.5.6 native Zephyr log reception and flood: all 349 captured lines are os DBG (260 scheduler locks, 31 unlocks, 57 mutex unlocks, 1 mutex lock).
- Set CONFIG_KERNEL_LOG_LEVEL_INF=y in the USB debug overlay to suppress kernel DBG at its source for both USB and RTT; keep INFO/WRN/ERR and other modules' prior levels. Add compile assertions preventing kernel DBG/global override in this lab.
- Preserve HID framing, descriptors (bcdDevice 0256), matrix scan and Python console v0.6. Subsequent user physical capture showed matrix and debug records instead of the previous OS flood; complete boot/core-drop verification pending. No measured queue overflow count was supplied.

## v0.2.5.6
- Record physical v0.2.5.5 raw matrix scan: five observed coordinates, 56 edges/28 pairs, all-released snapshot and no reported scan/queue errors. Roughly 90 Hz observed; not a latency result.
- Unified deferred Zephyr log backend forwards enabled LOG_DBG/INF/WRN/ERR, hexdumps and printk to independent USB debug HID; keep nonblocking RTT fallback, retain explicit USB-stack levels to avoid transport feedback, remove mirrored duplicates.
- 64-byte framed HID v1 with bounded 1024-byte records, packet sequence and truncation/loss diagnostics. Preserve two USB interfaces and endpoint intervals. Python console v0.6 supports old text and new framed reports, dynamic module filters, default suppression of status chatter, warning override, bounded history and save-all/visible.
- Portable wire C11 and UBSan tests, Python decoder/filter tests, C-to-Python interoperability and mocked Tk filter-preset smoke test passed. User verified native Zephyr log reception over USB, but flood prevented observation of other modules; see v0.2.5.6.1. Mixed-module acceptance remains pending. No electrical or matrix scan changes.

## v0.2.5.5
- Record physical v0.2.5.4 dual-interface HS enumeration and successful Python console reception (three status groups, no reported debug drops/rejects).
- Add portable matrix probe and isolated custom-matrix-debug target, with separate explicit matrix test gate; S open-drain/R pull-up, R0/R1 excluded, readback checks, fault cleanup, raw coordinate logs and periodic full snapshot. Keep keyboard release-only and original GPIO guards.
- All fourteen integrated C11 and UBSan host tests passed; user verified actual raw scan on five coordinates. Remaining matrix and full regression pending. No UICR change or actual key mapping.

## v0.2.5.4
- Record v0.2.5.3 enabled FS/HS build checksums and physical HS enumeration; corrected 00/00/00 class and neutral strings confirmed.
- Prioritize USB debug before matrix GPIO. Add isolated HS/FS dual-interface USB debug target: existing NKRO plus read-only FF00:0001 64-byte text HID, bounded nonwaiting log queue, RTT fallback and periodic status.
- Add Python HID Console v0.5 (decoder/filter self-test and syntax check passed); User verified physical HS dual-interface enumeration and live Windows console reception; full regression/checksum and extended runtime testing pending. No product GPIO or report-format changes to keyboard. 

## v0.2.5.3
- Migrate tracked source paths, custom BSP, internal symbols, build variables, human-readable messages, USB/BLE strings and documentation to neutral nRF54LM20A naming. No rewrite of historic Git commits or remote repository settings.
- Record v0.2.5.2 enabled FS/HS compile evidence. HS negotiation and descriptor correction remain pending physical confirmation.
- Update USB lab bcdDevice to 0x0253 to identify new descriptors; preserve authorized VID/PID, power declaration contract, FS/HS 1000 us interval, GPIO guards and all existing build targets.
- Add tracked-tree name audit and validate clean/forbidden text/path fixtures. All thirteen integrated native C11 and UBSan tests passed with 38 source/header blobs matched to the new tree. User verified FS/HS builds and physical HS enumeration; FS bench retest and nine-target regression still pending.


## v0.2.5.2
- Record user physical v0.2.5.1 FS enumeration evidence including explicit IDs and enabled HEX checksum.
- Fix standalone HID device class triple to 00/00/00 for FS and HS; lab bcdDevice=0x0252. Keep HID report unchanged.
- Add separate custom-usb-hs target with HS negotiation, FS fallback, 1000 us interval and RTT. Preserve FS target and previous hardware guards. User verified enabled FS/HS builds; physical descriptor and HS tests pending.

## v0.2.5.1
- Record nine user v0.2.5 HEX outputs and reported non-enumeration. Existing custom image intentionally disables USB, independent of DFU policy.
- Add isolated custom-usb-enum lab target with USB regulator/UDC app overlay, FS-only release reports and RTT VBUS/reset/configuration diagnostics. Keep original nine-target regression and BSP guards intact.
- Default compile-only; explicit test enable requires authorized IDs and reviewed bus-power descriptor. User verified enabled NCS HEX and physical Full-Speed enumeration; RTT, HS, sustained reports and other hardware validation pending. No programming or SDK changes.

## v0.2.5
- Record nine v0.2.4 user HEX builds and power version/checksum evidence.
- Add transport-neutral DFU staging/activation policy, authenticated-manifest admission contract, size/offset/version checks, chunk tokens, safe abort/recovery states and trial-boot eligibility.
- New standalone C11 and UBSan tests passed; integrate DFU self-test into host/keyboard suite. User reported nine NCS HEX outputs; full executed host suite and physical validation pending.
- Review NCS v3.4.3 MCUboot reference layout/API without changing partitions or enabling bootloader, cryptography, NVM writes, actual OTA or reboot. Preserve prior targets and hardware guards.

## v0.2.4
- Record nine v0.2.3 user HEX builds and controls version/checksum evidence.
- Add portable configurable power policy with qualified source/battery class, active/dim/sleep-candidate/shutdown-request decisions, idle timers, auxiliary brightness caps and sleep veto reasons.
- New standalone C11 and UBSan tests passed; integrate power self-test into host/keyboard suite. User verified nine NCS HEX outputs; full twelve-test host integration and runtime validation pending.
- No voltage/charge thresholds, real ADC, PM entry, power switching or PCBA programming. Preserve prior nine targets and board guards.

## v0.2.3
- Record nine v0.2.2 user HEX builds and LCD version/checksum evidence.
- Add portable independent full/half-step encoder decoder and bounded consumer usage pulse queue with release ordering and stale-epoch/fault protection.
- New standalone native C11 and UBSan tests passed; integrate controls self-test into keyboard/host suite. User verified nine NCS HEX outputs; full eleven-test host integration and runtime validation pending.
- No product pin activation, consumer report descriptor changes, or real media transmission. Existing keyboard reports and nine targets unchanged.

## v0.2.2
- Record nine v0.2.1.1 user HEX builds and version/checksum evidence.
- Review LCD module and panel documents privately; separate display processor protocol remains unverified.
- Add portable LCD status synchronization, dirty fields, coalescing, rate limiting, epoch/token protection and timeout/fault handling.
- Standalone new C11/UBSan tests passed; integrate LCD self-test into host/keyboard suite. User verified nine NCS HEX outputs; full host integration and runtime verification pending.
- No panel register commands or SPI/USB/power activation. Preserve nine targets and hardware guards.

## v0.2.1.1
- Record nine user v0.2.1 HEX builds; review both supplied CHROMA Rev.C specifications privately.
- Correct U16 I2C address to 0x6F and add 216/108 sparse PWM register serialization and independent configuration.
- Add callback-driven initialization, 8-bit PWM, GCC lab cap, config/current readback, latch and changed-frame tracking. Fault blocks further writes except best-effort shutdown.
- New native C11/UBSan mock bus tests passed; add keyboard/host self-test. No real I2C/SDB/power activation. User verified nine NCS HEX outputs; full host suite, electrical verification and real LED mapping pending.

## v0.2.1
- Record v0.2.0 user nine-target HEX build evidence and custom board/banner/checksum.
- Add 540-byte RGB logical channel core for two 216-channel banks and one 108-channel bank, explicit routes, brightness and dirty-bank mask.
- Add RGB host/keyboard self-test with synthetic mapping and invalid input checks. Standalone new RGB native C11 and UBSan tests passed.
- CHROMA Rev.C IC datasheets, real routing and register driver are pending; no GPIO/I2C/LED hardware activation. Preserve all nine targets and BSP guards. Full NCS and integrated host regression pending.

## v0.2.0
- Record nine v0.1.9 user HEX outputs and combined ESB/USB HID compile configuration.
- Add simulated tri-mode manager with explicit OFF/USB/BLE/RF requests, serialized start/send/stop actions and existing report encoders.
- Add initial and old-mode release, release-to-arm, session/epoch and stale completion checks, fault/timeout handling. No driver activation.
- Full seven native C11/UBSan self-tests passed; add keyboard mode self-test and regression build option for nine existing targets.
- User verified nine NCS HEX outputs; actual transport adapters, secure pairing, hardware switching, runtime latency and PCBA validation remain pending.

## v0.1.9
- Record eight v0.1.8 user HEX outputs and matching ESB configuration.
- Add independent dongle-bridge-dk app with combined ESB PRX and USB HID device-next, all-release-only report gating.
- Add portable latest-only bridge queue, offline/epoch/timeout accounting and sequence filtering; new state tests passed native C11 and UBSan against equivalent RF codec.
- Preserve old targets and product guards. USB enumeration requires authorized IDs; default receive-only mode. User verified all nine NCS HEX outputs and combined ESB/USB HID config; runtime, authenticated product pairing, physical keyboard and dongle remain pending.

## v0.1.8
- Record six v0.1.7 user HEX outputs and BLE HIDS/ZMS configuration.
- Add standalone ESB PTX and PRX DK targets using 2 Mbps and bounded manual test windows; all-release reports only.
- Add 32-byte frame codec, sequence tracking and portable self-test; native C11 and UBSan passed for new codec.
- Add ACK/fail/retry/sequence-gap diagnostics; no measured PER or RF rate claims. Preserve all prior targets and hardware guards.
- User verified eight NCS HEX outputs; physical RF validation pending. No product pairing, encryption, USB forwarding, or PCBA programming.

## v0.1.7
- Record five successful v0.1.6 HEX outputs and 1000/125 us DTS settings.
- Add independent BLE HIDS DK lab and portable 8-byte report encoder with rollover and boot/report mode format. USB NKRO remains unchanged.
- Add encoder self-test to existing host/keyboard test suite; new encoder native C11 and UBSan passed.
- Add manual 60s advertising, L2 security, single-bond ZMS settings and manual DK button test. Product GPIO/radio guards unchanged.
- User verified all six target HEX outputs and BLE config; pairing and host interoperability still pending. No product hardware activation or latency claims.

## v0.1.6
- Record v0.1.5 four user HEX builds and USB HS-enabled .config.
- Add separate 125 us HS USB DK throughput lab with FS 1 ms fallback; preserve 1000 us manual USB lab.
- Add two-buffer asynchronous refill and interval/callback/submit/error diagnostics using all-release reports only.
- No automatic key presses or product GPIO/USB activation. Default VID/PID still blocks enumeration. Callback rate is not proof of bus throughput; user verified target builds, runtime remains pending.

## v0.1.5
- Record v0.1.4 user-side three HEX builds; ELF self-test strings are not runtime results.
- Add 29-byte NKRO report protocol descriptor, encoder and one-byte LED output layout.
- Add report-encoding tests to the existing keyboard and host suite; native C11 and UBSan passed for new report code against key-state ABI.
- Add isolated USB device-next DK lab target, default enumeration blocked until authorized VID/PID is supplied. 1000 us endpoint interval, no 8 kHz claim.
- Retain original three build targets, custom board guards and local Data_Sheet exclusion. User supplied all four NCS HEX builds and HS configuration; enumeration and hardware validation pending.

## v0.1.4
- Record successful v0.1.3 user host tests and three NCS builds.
- Add configurable per-key timestamp debounce, logical keyboard usage bitmap mapping and simulated tests.
- Keep physical GPIO and product mapping disabled; no HID transport or PCBA programming.
- Native C11 filter tests and UBSan passed; user provided three NCS HEX builds and ELF strings; runtime validation pending.

## v0.1.3
- Record v0.1.2 user-side build evidence.
- Add portable 17 x 8 logical matrix scanner with abstract I/O, two scan orientations, complete-frame publication and raw press/release differences.
- Add shared host/keyboard simulated-I/O self-test and host test script.
- Preserve custom BSP and safety guards; no GPIO activation, debounce or HID transport.
- Ignore root Data_Sheet directory to prevent accidental uploads. No datasheet files added.
- Host C tests and three NCS builds passed in user environment; hardware validation pending.

## v0.1.2
- Record v0.1.1 user-side custom and DK HEX build evidence.
- Add shared boot diagnostics, FICR part/variant/package reads, reset flag reporting without clearing, configured clock summary and uptime.
- Print candidate matrix inventory without touching GPIO or UICR; add compile-time custom board guard assertions.
- Retain v3.4.3 SDK, existing BSP and build scripts; no USB/BLE/ESB or PCBA programming.
- v0.1.2 DK and custom HEX builds verified by user; runtime diagnostics pending.

## v0.1.1
- Retain NCS v3.4.3 and the proven v0.1.0 DK smoke-test structure.
- Add WSL build-only script with SDK tag verification and separate output folders.
- Add provisional nRF54LM20A custom keyboard board (RTT, no product GPIO activation).
- Document the 17 R / 8 S schematic matrix nets and review blockers.
- Read version banners from VERSION.txt in both applications.
- Preserve the Windows DK build path. No flash runner or automatic flashing.

Validation status: pending user-side DK keyboard/dongle and custom keyboard build. No product hardware qualification; custom dongle BSP remains pending.

- v0.2.5.14 configure hotfix: select the full keyboard role before Zephyr package initialization under sysbuild. Add build-role selftest and post-configuration checks; preserve version, signing key and layout.
