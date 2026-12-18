# Extended Consumer remap v0.2.5.11.3

Baseline b344c527ddfc3c01100ffbb3fbf8026798a23f7c. Same wired custom-keyboard-test-debug target, VID/PID and bcdDevice 0261. Keep existing FA62/70, 3 profiles x 3 layers, 2468-byte RRAM record, partition and private factory defaults. Keep report ID2 as ID + little-endian 16-bit Consumer usage; descriptor already covers 0..03FF. The runtime held Consumer bitmap widens to uint32_t for 28 allowlisted actions. Existing 8 indexes and codes remain stable. FA68 bytes 19..21 CC01 retained; bytes 22..24 CM01 advertise expanded set. Keyboard Test App v0.1.2 may enable new choices only with CM01.

Reference scope: public QMK Consumer keycode conversion in tmk_core/protocol/report.h and quantum/keycodes.h, plus USB HID Consumer usage 0196. Exact private reference product firmware and web remap catalogue were unavailable for inspection; no claim of exact catalogue or proprietary keycode parity. Standard System Control (power/sleep/wake) is a different usage page and not part of this Consumer-only change. No local RGB, haptic, microphone mute, macro, mouse, or transport changes.

| Native action | Consumer usage | Function |
| --- | --- | --- |
| 10B5 | 00B5 | Next track |
| 10B6 | 00B6 | Previous track |
| 10CD | 00CD | Play/pause |
| 10E2 | 00E2 | Speaker mute |
| 10E9 | 00E9 | Volume up |
| 10EA | 00EA | Volume down |
| 106F | 006F | Display brightness up |
| 1070 | 0070 | Display brightness down |
| 10B7 | 00B7 | Stop track |
| 10B3 | 00B3 | Fast forward |
| 10B4 | 00B4 | Rewind |
| 10CC | 00CC | Stop/eject (QMK eject mapping) |
| 1183 | 0183 | Media player select |
| 118A | 018A | Mail |
| 1192 | 0192 | Calculator |
| 1194 | 0194 | Local machine browser / file explorer |
| 1221 | 0221 | Browser search |
| 1223 | 0223 | Browser home |
| 1224 | 0224 | Browser back |
| 1225 | 0225 | Browser forward |
| 1226 | 0226 | Browser stop |
| 1227 | 0227 | Browser refresh |
| 122A | 022A | Browser favorites |
| 119F | 019F | Control panel |
| 11CB | 01CB | Assistant |
| 129F | 029F | Mission Control (macOS) |
| 12A0 | 02A0 | Launchpad (macOS, QMK mapping) |
| 1196 | 0196 | Internet browser launch |

Use existing native encoding 0x1000 OR usage (not QMK numeric keycodes). Example calculator press 02 92 01, release 02 00 00. Existing single-consumer arbitration retained: held usage takes priority; rotary Consumer pulse skipped while physical Consumer usage held. USB report delivery and OS response must be verified separately; not all usages are handled by all OS/app combinations. Integrated display brightness differs from external monitor control.

Run all existing host tests including test_keymap.sh, test_encoder_remap.sh, test_raw_api.sh, test_keymap_store.sh. Verify the new capability and representative codes with real host USB capture: physical key and rotary, especially 0192/0194/018A/0224/022A, all-up, profile/layer switching, cold boot. Retest existing volume and brightness. Old firmware can reject records containing new actions; restore compatible values or factory defaults before downgrading. Do not erase storage in a persistence test.
