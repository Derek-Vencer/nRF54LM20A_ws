# v0.2.0: tri-mode management core (simulation)

## v0.1.9 compilation baseline (2026-12-07)

Commit 028a4d8bc306fb104bbede6b49a5d7b52e63e2ad. User supplied nine HEX outputs: keyboard DK 111K, dongle DK 98K, custom keyboard 99K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K, RF-USB dongle bridge DK 242K. The bridge .config confirms ESB, 32-byte payload, ESB clock initialization, USB device-next, HS support, HID support and two HID IN buffers. DTS interval 0x3e8 (1000 us). Bridge HEX SHA-256: f2a050d776675dc71108a20ad8f945e6bd1114de7a30232f3ba265eb31639b0d. ELF contains bridge self-test strings. This is a compile/configuration result only; actual RF/USB bridging, self-test execution on the MCU, and host delivery are not established.

## New architecture

The portable mode manager consumes the existing logical key-state bitmap. Explicit requests select OFF, USB, BLE or RF. No automatic USB priority, cable detection, physical mode switch, saved mode, or simultaneous radio operation is implemented. OFF is the default. The manager emits abstract START, SEND and STOP actions, with at most one outstanding action, matching completion tokens and per-start session/connection epoch. No actual driver calls are made by this module or the keyboard self-test.

Normal switch sequence: old-mode all-release SEND completion -> old STOP completion -> new START completion -> fresh matching link ready -> new all-release SEND completion -> wait for a valid all-released key snapshot -> ACTIVE. If old link is unavailable, skip its release and record release_skipped; delivery cannot be guaranteed. Invalid or missing input while ACTIVE generates a release and requires re-arming. Link loss or a changed epoch re-enters the initial-release/re-arm flow. Unchanged encoded payloads are suppressed. RF output in memory uses the existing 32-byte lab frame with incrementing sequence; USB is 29-byte NKRO and BLE is 8-byte 6KRO. Synthetic nonzero RF reports in tests are not transmitted.

The action timeout is 1000 ms as an initial software test parameter, not a latency specification. A failed or timed-out action enters FAULT and blocks further actions. The manager cannot itself stop hardware or cancel DMA; the future supervisor must quiesce all adapters and callbacks before reinitializing. STOP completion must mean hardware and transfers are quiescent. Adapter SEND completion must be matched to its token/session/epoch; it is not proof of host consumption. A lost connection can leave remote state unresolved, so a real dongle must implement authenticated session recovery and fail-safe release.

This latest-snapshot core is not a lossless key-edge queue. It intentionally has no RF heartbeat, BLE/RF coexistence, USB HID idle scheduler, production pairing, or security implementation. Do not connect its RF SEND actions directly to the existing unauthenticated bridge. The existing DK labs remain separate and unchanged; product GPIO/USB/radio remain disabled. Product driver adapters, mode switch GPIO, VBUS policy, RF session security/heartbeat, physical matrix, USB VID/PID, and actual end-to-end testing remain gates before production integration.

## Test and build

Native C11 and UBSan executed the full seven host self-tests using copies of the actual existing portable source files and new mode-manager sources. The tests cover simulated USB -> BLE -> RF actions, one in-flight action, initial/old-mode release, held-key gating, stale session and completion filtering, changed connection epoch, invalid snapshot, offline old-mode release skip, duplicate payload suppression, RF sequence encoding, failed STOP, action timeout and timestamp wrap. No actual radio or USB transmissions occurred. The keyboard DK/custom startup runs the new simulated mode self-test after the prior tests; it still has no physical transport adapter.

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh regression
```

The new regression option builds all nine existing targets, using the same SDK check, paths and pristine build commands. The old all option still builds the two DK bring-up targets only. There is no flashing or SDK modification. NCS v0.2.0 compilation remains pending user verification.

```bash
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'MODE_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
find "$HOME/nrf54lm20a_build" -name zephyr.hex -exec ls -lh {} \;
```

ELF strings only establish that the test and version messages are linked. Host script output and later actual RTT logs are distinct forms of evidence. Do not flash these images to nRF54LM20A PCBA.
