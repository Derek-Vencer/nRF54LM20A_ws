# Consumer and display remap v0.2.5.11.2

Baseline 73c30176906670f23b3ed201e4975bb38a7df081. Existing target custom-keyboard-test-debug, same VID/PID, FF60 command layout and FF00 diagnostics; new firmware version and bcdDevice 0261 to distinguish descriptor revision. Preserve private factory defaults, existing RRAM record and partition. Existing 6 native codes remain unchanged. Add 106F screen brightness up and 1070 screen brightness down (Consumer Page 0C usages 006F/0070); FA62/70 continue using native 16-bit action values, not raw usage alone. FA68 bytes 19..21 are CC01 (ASCII CC and version byte 01). No change to EN/TS/NV/LY markers.

| Action | Usage | Native action |
| --- | --- | --- |
| Next track | 00B5 | 10B5 |
| Previous track | 00B6 | 10B6 |
| Play/pause | 00CD | 10CD |
| Speaker mute | 00E2 | 10E2 |
| Volume increment | 00E9 | 10E9 |
| Volume decrement | 00EA | 10EA |
| Display brightness increment | 006F | 106F |
| Display brightness decrement | 0070 | 1070 |

Report ID 2 now has one 16-bit little-endian usage (ID + two bytes) using Windows display-brightness sample descriptor's Consumer Control array, logical/usage range 0..03FF. All-up is 02 00 00. Existing keyboard ID1 (30 bytes), interface endpoint size and debug/API reports unchanged. One Consumer usage active; retain the currently held usage until released, then choose the first remaining in table order. Rotary pulses are admitted as a pair, and skipped while any physical consumer usage is held (not allowed to interrupt it). Keyboard and consumer usage can coexist. Physical KEY_EVENT log shows action, CONSUMER log shows queued usage (not proof of OS delivery). Press/release and rotary output work through the existing map resolver; no new local functions, no changes to mic mute/polling/haptic/RGB. No forced default rotary assignment or factory map change.

Microsoft documents standard brightness usages for integrated mobile panels; desktop external monitors may need a host-side DDC/CI solution and are not guaranteed to react. Reconnect USB after flashing, inspect the actual report descriptor and report lengths, confirm volume up/down, mute, playback, integrated display brightness and all-up for physical and encoder actions. Verify saved remaps after cold boot; avoid mass erase. Test concurrent physical consumer keys, ordinary key held during encoder rotation, and RRAM regressions. New codes on downgrade are not accepted by old storage validator; export/restore compatible maps before downgrading. Host test scripts expanded; complete NCS build and Windows/PCBA tests pending.
