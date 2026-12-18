# v0.2.5 DFU/OTA staging and trial-boot policy (simulation)

## v0.2.4 compile evidence (2026-12-07)

Baseline c6ff572532d4de6edc967b8691951092572a5a27. User reported nine HEX outputs: keyboard DK 154K, dongle DK 98K, custom keyboard 142K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K and RF-USB bridge DK 242K. Custom HEX SHA-256: fcb53f0ee56829154fedec3914504607f1721566f2bf0a63d10f52a8471306c4. ELF strings include the correct v0.2.4 banner and POWER_SELFTEST outcomes. This is compile evidence only, not execution of host or target tests or physical power validation.

## Policy

- Single-owner, transport-neutral, one image per update. IDLE -> RECEIVING -> VERIFYING -> VERIFIED -> MARKING -> REBOOT_READY. Any pre-mark failure requires ABORT_REQUIRED cleanup; failure/uncertainty after a test boot request requires RECOVERY_REQUIRED. Never erase staging blindly after a possible boot mark. The caller must reconcile actual boot metadata and quiesce old operations before resetting policy state.
- Admission requires an authorized update session, qualified stable power, quiesced conflicting I/O (including keyboard/media release and completion where applicable), verified staging capacity and ownership, confirmed current image, revert-capable boot configuration, and authenticated manifest from a trusted verifier. Only the locally configured target is accepted. A monotonically increasing release number and security-counter floor are checked; actual trusted provisioning, persistence and bootloader enforcement of the counter are not implemented. No product identifiers, version-counter mapping or signing keys are assigned by this release.
- Receive only sequential nonempty chunks within declared size, one pending write; verify exact offset and remaining size without addition overflow. Count bytes only on a successful durable staging-write completion with the current token. No primary writes, actual buffer handling, erase, NVM persistence or resumable transfer provided. Backend must perform bounded I/O and own immutable staged data through verification and activation, handle retries and timeouts, and continuously monitor gates. Verify/mark callbacks must be serialized and quiesced on cancellation. Tokens are for chunk completions only.
- Finish requires the exact declared length and no pending write. Trusted image verifier must authenticate the exact staged bytes and metadata; compare target, length, release, counter and SHA-256 digest identity with the authenticated manifest. The C core does not calculate SHA-256, validate a signature, parse an MCUboot image, authenticate a session, or provide a security boundary. The test uses synthetic digest/verification results, not signed firmware.
- Only test boot activation is eligible; no permanent upgrade or automatic reboot. If the backend confirms marking success, recheck gates before any reboot. A fault before marking requires safe staging cleanup; ambiguous marking or post-mark gate loss needs recovery/reconciliation. `nrf54lm20a_dfu_busy()` is an interlock candidate for power-policy update_busy, not yet wired to runtime.
- Trial decision after actual reboot uses trusted boot metadata, persisted authenticated expected image identity, matching running image, revert support, safe power and quiesced I/O. Health pending -> HOLD, pass -> CONFIRM_ELIGIBLE, fail -> REVERT_REQUEST. No actual boot confirmation, reset, watchdog or rollback action. A product supervisor must define real health checks and bounded recovery, avoid committing incompatible persistent settings or security counters before confirmation, and handle power cuts. Never trust host flags or RAM across reboot.
- USB/BLE/RF transfer and LCD/dongle coordination are deferred. No actual transport or bootloader enabled, no changes to DTS, UICR, partitions, NCS, GPIO or the existing nine compile targets. No firmware write or product PCBA flash.

## NCS v3.4.3 reference layout and integration

Reviewed exact SDK source at ncs-v3.4.3: `dts/vendor/nordic/nrf54lm20a_cpuapp_partition.dtsi` includes `nrf54lm20_a_b_cpuapp_partition.dtsi`. Reference non-FLPR layout (offsets relative to cpuapp RRAM, not a newly assigned product map):

| Partition | Offset | Size |
|---|---:|---:|
| MCUboot | 0x000000 | 62 KiB |
| image-0 | 0x010000 | 968 KiB |
| image-1 | 0x102000 | 968 KiB |
| storage | 0x1F4000 | 36 KiB |

WITH_FLPR_PARTITIONS changes image slots to 920 KiB, image-1 offset 0x0F6000 and storage offset 0x1DC000. The actual DTS and future sysbuild/Partition Manager output must be verified; slot size is not max signed-image capacity. Account for image header, TLVs, trailers, alignment and mode-specific reserved space. Existing `--no-sysbuild` regression script does not establish a working MCUboot image. No partition edits in v0.2.5.

For a separate official DK lab: inspect Nordic sysbuild/MCUboot support, validate slot geometry, select a revert-capable mode, provision an authorized private signing key locally (never commit or use a publicly known sample key for production), choose trusted target identity and protected rollback counters, and verify signed image/bootloader artifacts. Use a controlled wired management path first; BLE and proprietary RF update transports follow separate security and interoperability reviews. SDK APIs inspected: `boot_request_upgrade(BOOT_UPGRADE_TEST)`, `boot_is_img_confirmed()`, `boot_write_img_confirmed()`. Trial/revert behavior depends on actual MCUboot mode; the APIs are not called by this release.

References:
- https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/dts/vendor/nordic/nrf54lm20_a_b_cpuapp_partition.dtsi
- https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/include/zephyr/dfu/mcuboot.h
- https://github.com/nrfconnect/sdk-zephyr/tree/ncs-v3.4.3/samples/subsys/mgmt/mcumgr/smp_svr

The reviewed SMP sample matrix does not explicitly list the nRF54LM20 DK; do not assume the sample builds or is safe to deploy without porting/validation.

## Verification

New standalone policy and self-test actually compiled and executed with native C11 (-Wall -Wextra -Werror -pedantic -O2) and UBSan (-O1 -fsanitize=undefined -fno-sanitize-recover=all), PASS on both. Covers admission, wrong target/release/counter/size, write bounds/ordering/duplicate completion, cancellation, storage failure, power gate failure, unauthenticated/mismatched verification, token exhaustion, test request order, uncertain boot metadata, cleanup and trial decisions. No cryptographic test, actual erase/write, signed boot or rollback has been performed. Integrated thirteen-test host suite and nine NCS builds pending user verification.

```bash
bash scripts/test_matrix.sh && bash scripts/build.sh regression
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'DFU_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

Next hardware/bootloader gate: real board and recovery interface, approved keys/target identity, secure boot and storage map, qualified source and battery, trusted manifest and actual verification, transactional metadata, timeout and power-failure recovery, update interruption at erase/write/mark/reboot/confirm, signed-image rejection and revert tests. Preserve old firmware/settings until verified safe. No product flash.
