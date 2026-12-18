# v0.2.5.7 full R matrix bench probe

Baseline: ac59c2c4dc78f95581dcf7a9728d3138a11424c1, v0.2.5.6.1.

## User physical evidence (2026-12-07)

The all-key attempt captured 96 distinct raw coordinates with matched PRESS/RELEASE records. Per-S counts (S0..7): 14,14,14,13,12,11,13,5. Observed R masks: 0fffc,0fffc,0fffc,0effc,06ffc,0ff94,07ffc,0007c. User's reference matrix diagram was compared privately; the diagram itself and raw user log are not published. There are 136 electrical positions, not 136 necessarily fitted switches. The displayed US-layout standard positions total 104 assuming alternate EU/JP positions are not fitted; 91 observed plus five auxiliary positions. Do not infer exact fitted SKU or fault from a missing event. R0/R1 were deliberately omitted by prior source. R16 and remaining auxiliary coordinates are already scanned; their absence is not explained by NFC exclusion. Additional functional-switch actuation and electrical checks needed. The supplied USB debug queue samples all show q=0, drop=47, rej=0 and progressing submitted/completion counts; no increase in the visible cumulative debug drop count during this interval. The origin of the 47 earlier drops, logger core_drop, host loss and edge omissions cannot be determined from the filtered capture. No prior image hash supplied.

## Full R option

Original probe mask excludes bits for P1.01 and P1.02: 0x700787f8, logical R mask 0x1fffc. Full R mask is 0x700787fe, logical mask 0x1ffff. Board-specific R0/R1 use P1.01/P1.02 shared with NFC. Source verified against NCS v3.4.3 manifest's hal_nordic revision 971c04e887fccbeabab23037f5ba238bef789adc: nrfx/hal/nrf_nfct.h exposes nrf_nfct_pad_config_enable_set/check; MDK nrf54lm20a_global.h defines secure peripheral alias; system_nrf54l.c shows volatile PADCONFIG disable in secure startup. The lab uses these HAL calls on NRF_NFCT_S after explicit enable and before GPIO ownership of R0/R1. Verify readback is disabled before adding R0/R1. NFCT remains disabled in DTS; no driver or nonsecure image allowed. This writes only the volatile NFC pad configuration, not UICR, flash/RRAM, or access protection. Does not automatically restore NFC on USB suspend; pins are disconnected on observed loss of USB, pads remain in GPIO mode until reset. No NFC functionality in this lab.

Before full mode, check the actual board revision and net continuity for P1.01/P1.02; confirm there is no NFC antenna or conflicting circuit and matrix pull/power/polarity are correct. Use the previously reviewed current-limited bench conditions and preserve recovery access. The runtime readback and idle checks do not establish electrical safety. The extra option defaults to 0; invalid values or full mode without explicit USB/matrix enables fail the build. On unqualified board, leave full R disabled. Existing GPIO masks, R16=P1.10, S0..7, 50 us settling and 10 ms nominal period stay unchanged. Keyboard report remains all-release, USB VID/PID 195D/9000, 100 mA prior lab descriptor, bcdDevice 0257. Retain USB logger and kernel INFO setting.

Coverage: two tagged MATRIX_COVERAGE messages every 2 s while a valid matrix frame is available. P= and R= each contain eight five-digit hex masks ordered S0..S7 (bit r identifies Rr). They accumulate actual raw press/release transitions before the edge-log budget, since boot; no synthetic releases on disconnect. Intersection P & R per S shows both edge directions observed, not a physical key count or a debounced event history. Masks reset at reboot, persist through reconnect. After testing, capture both masks, the final MATRIX S snapshot, DEBUG and NRF54LM20A_DEBUG diagnostics. Python HID Console v0.6 unchanged; new tag discovered automatically and may be hidden in filter.

## Build and acceptance

From NCS v3.4.3 shell, in nrf54lm20a_firmware:

```bash
export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_MATRIX_TEST_ENABLE=1
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v0257"
bash scripts/check_neutral_names.sh && bash scripts/test_matrix.sh && bash scripts/test_debug.sh && NRF54LM20A_MATRIX_FULL_R=1 bash scripts/build.sh custom-matrix-debug
```

Use the full R flag only after the board review above. Otherwise pass 0. Verify -DNRF54LM20A_MATRIX_FULL_R=1 and -DNRF54LM20A_MATRIX_TEST_ENABLE=1 in build.ninja. HEX: keyboard_custom_matrix_debug/zephyr/zephyr.hex. Preserve previous tested HEX. On full build expect NFC PADCONFIG=GPIO (runtime), R0/R1 enabled; then RUN R0..16 S0..7 RAW period=10ms mask=700787fe. If a fault or no boot occurs, stop and use prior image and RTT, do not bypass protections. Test R0/R1 standard keys individually before any wider retest; confirm coordinates. Separately test actual fitted special positions, including R16/S5..7, R15/S6, R7..R16/S7. Rotary motion is not the same as the encoder push switch; rotation decoder not activated. If R16 special positions remain absent, verify S strobe and R16=P1.10 net/connector/diode/switch continuity and pressed voltage. No reassignment of R16 or changes to unverified key mapping.

## Verification

Strict native C11 and UBSan integrated host suites executed locally, 14/14 each. Updated probe header, source, selftest, unchanged matrix scan source/header and host main hashes matched staged Git tree. Partial 120 and full 136 mock positions, full masks, excluded NFC positions in partial mode, all 17 read/write error injection positions in both modes and full-mode NFC input stuck low verified. Mock results do not establish real register access, electrical pin ownership or target compile. NCS compilation, full-mode board validation and final matrix coverage remain pending. User can run the wire regression script and keep console v0.6.
