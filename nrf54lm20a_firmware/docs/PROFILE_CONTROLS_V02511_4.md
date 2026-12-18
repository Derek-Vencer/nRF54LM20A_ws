# Profile and momentary layer control remap v0.2.5.11.4

Baseline fc98aa14b74aa05b58f2ec10959bb6fa2e81d42f. Existing wired custom-keyboard-test-debug target, USB descriptor/bcdDevice, RawHID commands and 2468-byte RRAM snapshot unchanged. No private factory default change; keep the previously reviewed default header.

| Native action | Behavior |
| --- | --- |
| 3001 | Select Profile 1 on press |
| 3002 | Select Profile 2 on press |
| 3003 | Select Profile 3 on press |
| 3000 | Cycle 1 -> 2 -> 3 -> 1 once per press |
| 2001 | Fn: momentary Layer 1 |
| 2002 | Fn_1: momentary Layer 2, no Fn prerequisite |

Profile actions are internal, not OS HID usages; holding never repeats, release does not undo profile, no RRAM write when the final profile is unchanged. Existing deferred save policy applies. Fn/Fn_1 are held-action controls: in Auto, masks 01 idle, 03 Fn only, 05 Fn_1 only, 07 both. Highest enabled layer wins; transparent falls through other enabled layers and base. Releasing both returns to Layer 0; releasing one leaves the other effective. Previously held ordinary actions keep their original press-time usage until release. Explicit App-forced layer 0/1/2 continues to override physical Fn selection; choose Auto for physical tests. Layer override/held state is never persisted. Direct Profile actions are new and require FA68 capability bytes 25..27 PC01; keep CC01/CM01 and all other markers. Existing FA62/70 use native keycodes, not reference project codes. The new controls are supported on all physical switches including encoder push, not rotary CW/CCW slots. Remap each profile's base separately (or set the upper layers to transparent); otherwise a selector can disappear after profile switch.

Use scripts/test_profile_controls.sh plus existing matrix/debug/keymap/raw_api/storage/encoder tests. It exercises 54 API action mappings, all nine start/target selections, cycle wrap, held actions, both Fn keys, forced/Auto and storage codec. Verify on hardware: stage and write each map, choose Auto, press direct selectors/cycle and inspect profile readback, test Fn and Fn_1 individually against distinct A-key values, release, reconnect after SAVE OK. Check PROFILE KEY/LAYER KEY debug messages and 28 consumer actions regressions. Physical USB and RRAM tests pending. Older firmware cannot load snapshots containing new direct-profile action values; restore compatible mappings before downgrading.
