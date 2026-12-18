# v0.2.1.1 CHROMA register driver (mock bus only)

## v0.2.1 build evidence (2026-12-07)

Baseline 506f012b35db6347e97d1ecda5dbeeb434d69eb5. User reported nine HEX outputs: keyboard DK 127K, dongle DK 98K, custom keyboard 114K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K, RF-USB bridge DK 242K. Custom HEX SHA-256: e3ddc13d58c231ec0e067d5484bc17b29f2ade3244570c7d98d519cb9b2be759. RGB self-test strings and version are linked; this is build evidence, not runtime self-test output.

## Specification review and correction

Reviewed the user-supplied CHROMA-216 U1658A Rev.C (2026-02-09) pp.6-7,10,16-22 and CHROMA-108 U1659A Rev.C pp.6-7,9,11-16,19; checked schematic V1.2 sheets 3 and 5. Do not publish the source PDFs. The U16 prior 0x7F candidate was an arithmetic error, not a reserved-address requirement. Correct unshifted I2C 7-bit addresses from the straps/table: U10=0x60 (C0/C1 on wire), U11=0x63 (C6/C7), U16=0x6F (DE/DF). Actual straps/ACK need board verification.

- Both ICs support I2C up to 1 MHz; schematic uses 1.9 V VIO, 5.1 V LED supply and 3.3 kOhm bus pullups. Check controller capabilities and rise/fall time before choosing clock speed. Proposed first physical bus speed 400 kHz, not configured by this release.
- PWM page 0 CS1..14, page 1 CS15..18. Each adjacent SW pair uses two high bytes and a shared low-nibble byte. Same 18-register CS stride for both parts; 216 uses all 18, 108 uses only first 9. Never fill the 108 gaps. Implement only 8-bit mode (high bytes, low nibbles zero); the PWM figures are the mapping authority where example captions differ.
- CHROMA-216 uses SWS=0000, CHROMA-108 SWS=1011 for six independent SWs. Do not copy the 216 config into 108. Config values with PWMM=01: shutdown 0x02/0xB2, run 0x03/0xB3. PFS=000 (nominal 72 kHz PWM in this mode), SCM off.
- Unlock/page select, soft reset, software blank, configuration and current readback, CS scaling, zero PWM initialization, enable with GCC=0, latch while enabled, then low GCC. Apply changed full-device frame and latch once; unchanged frame skips bus writes. No cache commit on failed operation.
- GCC lab cap=8, SL=255, peak-current calculation about 1.25 mA per active sink at full scaling. This is an engineering cap, not a verified electrical safety limit. Reset wait 5 ms is an engineering placeholder, not a documented vendor minimum. Actual initialization timing and reset behavior need vendor/bench confirmation. Fault stops further frame updates and attempts GCC=0 and software shutdown. Persistent bus failures can defeat blanking: future supervisor must drive shared SDB low and manage power safely. No real bus callback, SDB GPIO or power control provided in this release.
- Open/short, phase shift/deghost selection, 12-bit/dither, gamma, real RGB route table and asynchronous scheduling remain deferred. No actual LED writes, no PCBA programming.

## Tests and build

Native C11 (-Wall -Wextra -Werror -pedantic) and UBSan passed twice each for the new register driver and mock bus self-test. Tests cover three candidate device addresses, all logical channels, page boundaries, 108 gaps, config values, initialization ordering, latch, unchanged-frame suppression, readback mismatch, invalid address/current/length, and single-transaction failure at each initialization/frame step. The mock assumes SDB high, a successful reset clears pages, and the recovery bus is available; it is not an electrical simulation. Existing RGB core unchanged. New mock self-test is added to host suite and keyboard DK/custom startup. Full nine-test integration and nine NCS builds pending user-side verification.

```bash
bash scripts/test_matrix.sh
bash scripts/build.sh regression
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep -E 'CHROMA_SELFTEST|RGB_SELFTEST|nRF54LM20A'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

## Performance and integration gate

A full changed frame writes 18 PWM transactions, four page-select transactions and one latch per device. With I2C address/register overhead and ACK bits, all three devices require about 8,667 SCL cycles (810 PWM data bytes + 108 row address/register bytes + 36 page-select bytes + 9 latch bytes, each with ACK; about 21.7 ms at 400 kHz or 8.7 ms at 1 MHz), excluding START/STOP, software overhead, and retries. This is an estimate, not measured bus performance. Keep synchronous register writes out of matrix/HID latency-critical paths; future low-priority worker should prioritize dirty banks and coalesce updates. Verify exact board GPIO, shared SDB sequencing, I2C addresses and signaling, real LED routing, power limits and host behavior before physical integration. All existing hardware guards remain.
