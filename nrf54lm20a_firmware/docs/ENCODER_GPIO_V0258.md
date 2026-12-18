# v0.2.5.8 dual encoder rotation diagnostic

Baseline c4fa38fd4f4c05f2df0f2a89459bf2804253819c (v0.2.5.7).

## Physical matrix evidence, 2026-12-07

Combined user captures cover 123 distinct coordinates with paired raw press/release coverage. The final inferred S0..S7 masks (both directions) are 0ffff,0ffff,0ffff,0efff,06ffd,0ff97,1ffff,1ffff; counts 16,16,16,15,13,13,17,17. Push switch R0/S7: 344 ms; R15/S6: 268 ms; both passed raw edge test. These times are hold times, not latency. Thirteen electrical positions are unobserved; fitted-key completeness requires the actual assembly keymap. Debug q=0, drop=47 unchanged and rej=0 in supplied samples; not proof of loss-free host logging. Rotation is separate from push switches.

## Scope and safety gate

The v0.2.3 portable Gray-code decoder is reused; two separate A/B GPIO interrupt capture instances and a common enable output are added only to custom-encoder-debug. Edge callbacks read physical levels and decode under a lock; no USB or logging in IRQ context. Same-port reads use one register read, different-port reads are repeated best-effort observations. Fast rotations, bounce, coincident edges and IRQ latency can lose cycles; IRQ/invalid/read/queue/log-omit counters and final step totals are diagnostic, not guaranteed accuracy. Status counts reset at boot and persist across link epochs. Step counts are independent of queue overflow/log throttling. Labels CW/CCW follow the configured direction convention until calibrated by actual rotation. Raw output is bounded (4 raw plus 4 step records per 100 ms for both encoders combined). Pending events are discarded and counted on pause. No consumer HID actions or nonzero keyboard reports. Existing matrix polling, USB VID/PID/power declarations and vendor HID protocol retained; bcdDevice 0258.

The supplied private USB main board, module and key matrix drawings were cross-checked for all five signals and the external pull/filter topology. The bench configuration uses a driven active-high pull-up supply and physical A/B inputs without internal pulls for the reviewed grounded-contact circuit. The reviewed board overlay is provided separately; no proprietary GPIO values or drawings are committed. Detent level 3, four edges and non-reversed polarity are initial calibration choices only; mechanical detents and CW/CCW require physical measurement. Confirm actual board revision, module/connector continuity, external pull/filter and supply, polarity/drive mode and current budget, absence of conflicting pin owners (including SWD, NFC, matrix, clocks, flash and other peripherals), and the required GPIOTE instances. The adapter rejects duplicate assignments and conflicts with the full matrix masks; that check is not a full pin-ownership or electrical safety audit. GPIO enable remains inactive after observed USB pause; before first activation the external circuit must have a safe reset state. Cleanup is best effort and errors latch until reboot. No permanent configuration changes.

Use the placeholder encoder.overlay.example as a guide, NOT as a flash-ready overlay. Enable only verified GPIO ports and their GPIOTE instances for the secure application; the existing matrix GPIO ports also need their associated GPIOTE nodes enabled by the private overlay if the GPIO driver requires them. Do not publish the reviewed pin map. GPIO interrupts remain disabled in the original matrix-only target. The encoder target enables the global nrfx interrupt backend. The pinned NCS v3.4.3 GPIO driver then requires the associated GPIOTE nodes for enabled GPIO ports with a gpiote-instance property, even for polled matrix inputs. This changes their GPIO backend path, not the matrix algorithm; repeat the full matrix regression. If no verified overlay is available, continue using custom-matrix-debug; the encoder build fails closed.

## Build

From the NCS v3.4.3 shell, nrf54lm20a_firmware directory, with the previously reviewed USB/matrix settings:
~~~bash
export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_MATRIX_TEST_ENABLE=1
export NRF54LM20A_MATRIX_FULL_R=1
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v0258"
bash scripts/check_neutral_names.sh
bash scripts/test_matrix.sh
bash scripts/test_debug.sh
# Matrix-only regression (works without a private encoder overlay):
bash scripts/build.sh custom-matrix-debug
# Only after the hardware review described above:
export NRF54LM20A_ENCODER_TEST_ENABLE=1
export NRF54LM20A_ENCODER_OVERLAY=/absolute/path/to/reviewed-private-encoder.overlay
bash scripts/build.sh custom-encoder-debug
~~~
Full R setting requires the same reviewed volatile NFC-pad conditions as v0.2.5.7. Preserve the prior tested HEX and recovery path. The new encoder HEX would be at keyboard_custom_encoder_debug/zephyr/zephyr.hex beneath the build root. The schematic mapping and enable topology have been reviewed, not measured on the actual board. NCS target compile, physical GPIO/IRQ operation, matrix regression, electrical levels, timing and physical validation remain pending. Do not flash an unreviewed image.

## Acceptance

Use Python HID console v0.6; enable ENCODER_INIT, ENCODER_RAW, ENCODER, ENCODER_STATUS, MATRIX_RAW, MATRIX_COVERAGE and DEBUG filters. Verify the initial AB state, then rotate each knob individually by 10 physical detents CW and 10 CCW slowly, noting counters after each direction. Configure the direction/detent parameters to match actual hardware; repeat with rapid turns, reversal and both knobs. A wrong configured step ratio or direction is a calibration failure, not proof of hardware failure. Verify no stationary false steps, other encoder count unchanged during individual rotation, matching step totals, no new read/queue errors; record invalid transitions and omitted log counts separately. Recheck both push switches and matrix mask regression. Check disconnect, suspend, reconnect and stop/restart behavior without driving unknown outputs. Test only on a qualified, current-limited bench with recovery access. No product HID mapping or latency claims.
