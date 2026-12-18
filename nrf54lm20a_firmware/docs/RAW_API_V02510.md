# v0.2.5.10 RawHID version/profile/keymap lab

Baseline 07c290ec0323b08055cc5446ff2a524980750171. Separate opt-in custom-api-debug target. Existing keyboard/consumer HID and FF00 debug HID are unchanged. New top-level FF60:0061, no Report ID, 32-byte IN and OUT, 1 ms endpoints; HIDAPI writes 0x00 prefix plus payload. VID/PID remain the explicit bench values 195D:9000. bcdDevice 0260 is a monotonic descriptor revision; firmware semantic version comes from VERSION.txt.

| Request prefix (hex) | Action | Response |
| --- | --- | --- |
| FA 01 | Firmware version | ASCII FW 0.2.5.10, zero padded |
| FA 60 pp | Select active profile 1..3 | No reply, use FA 68 readback |
| FA 68 | Read active profile | pp, active layer bitmask, highest active layer, 4B 4D 01, zeros |
| FA 70 pp ll rr ss | Read single key | pp ll rr ss key_hi key_lo, zeros |
| FA 62 pp ll rr ss key_hi key_lo | Write single key | No reply, use FA 70 readback |

Profile is one-based on wire; layer 0..2, R 0..16, S 0..7. Map[pp-1][ll][ss][rr]. Upper layers are selected by physical momentary controls, not by the editor's layer field. Mask 1/3/7 means base/base+L1/base+L1+L2 (5 possible if L2 held after L1 release). Highest active layer is not necessarily the layer of a transparent key. Existing held actions stay latched until release. The internal action codes are not QMK special-key encodings: ordinary usage 4..E7, NONE 0000, transparent FFFF (upper only), supported consumer 10B5/10B6/10CD/10E2/10E9/10EA, layer 2001/2002, profile-next 3000, local 4001..40FF. Unsupported values (e.g. 7E42) reject. Invalid commands get no reply; check API reject counter and SET via readback. Other reference commands are not implemented. All edits/profile RAM only; no persistent storage or RGB activation.

USB callback enqueues up to eight requests (copy only), main loop dispatches at most two per pass, separate aligned asynchronous input buffer retained until completion. FIFO reply backpressure; discard old queued requests on interface/session reset, suspend/resume or VBUS removal. An already executing request cannot be undone. Callback is not proof of successful host delivery. Read-only debug remains independent.

Use NCS v3.4.3 toolchain and the previous private keymap header/encoder overlay. Set NRF54LM20A_RAW_API_TEST_ENABLE=1 and new build root. Run scripts/test_raw_api.sh in addition to existing tests; scripts/build.sh custom-api-debug. Compile only; qualify descriptor, USB endpoint allocation, and bench board before physical test. Use app v0.1.1 Version, Get/Set Profile and Get/Set single key, and debug console for layer mask (app v0.1.1 displays only profile). For live mask inspect raw FA 68 reply or compatible updated app. Profile and keymap writes must be read back. Confirm correct flash build, re-enumeration, all-up on reconnect, profile switching while keys held, 9 independent maps, Fn+F1 mapping per private defaults. No Windows/target test asserted.
