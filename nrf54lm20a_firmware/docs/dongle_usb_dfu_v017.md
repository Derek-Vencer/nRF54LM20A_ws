# Claudia T1 Dongle USB DFU lab v0.1.7 / Test App v0.1.53

Keyboard v0.3.0.51 unchanged. Baseline Dongle v0.1.6 RF configuration:
VID/PID 195D:9001, same vendor HID reports and endpoints, GRTC/System LFCLK/RC,
normal WFI, standalone ESB. Only explicitly selected signed build includes DFU.
Not the Clara factory updater format, not compatible with its bootloader.
No RF DFU, BLE DFU change, production pairing or keyboard forwarding.

## Build (NCS v3.4.3 WSL)
First create a separate local key ONCE if it does not exist. Never overwrite or
publish a key. Keep secure offline backup; replacing it breaks future updates.
```bash
mkdir -p "$HOME/nrf54lm20a_config"
umask 077
test -e "$HOME/nrf54lm20a_config/dfu_dongle_p256.pem" || openssl ecparam -name prime256v1 -genkey -noout -out "$HOME/nrf54lm20a_config/dfu_dongle_p256.pem"
chmod 600 "$HOME/nrf54lm20a_config/dfu_dongle_p256.pem"
export NRF54LM20A_DFU_SIGN_KEY="$HOME/nrf54lm20a_config/dfu_signing_p256.pem"
export NRF54LM20A_WIRELESS_DFU_SIGN_KEY="$HOME/nrf54lm20a_config/dfu_wireless_p256.pem"
export NRF54LM20A_DONGLE_DFU_SIGN_KEY="$HOME/nrf54lm20a_config/dfu_dongle_p256.pem"
bash scripts/build_dongle_dfu.sh 0.1.7.0
bash scripts/build_dongle_dfu.sh 0.1.7.1
```
Release/v0.3.0.51/DONGLE_DFU/v0.1.7.0 and v0.1.7.1 contain the separate
bootstrap HEX, DDFU package and SHA256 files. Both versions must use same Dongle
key. Bootstrap installs MCUboot and confirmed application; DDFU writes only
secondary slot. Never load onto Keyboard or unrelated Clara PCBA.
This is a candidate, not an authorized production flashing plan: examine
generated DTS, signed headers, slot sizes, bootloader .config and verify RRAM
layout. Back up existing firmware and inspect/clear stale secondary trailer
using a reviewed programming plan before installing initial bootstrap. Do not
erase UICR or use full-chip recovery indiscriminately.

## Update
Run tools/nRF54LM20A_Keyboard_Test_v0.1.53.py (Python 3.11/hidapi).
Connect exactly one Dongle, stop RF test. Query Dongle DFU status, confirmed
v0.1.7.0. Choose signed v0.1.7.1.ddfu in Update Dongle firmware. App validates
package target and digest; device authenticates ECDSA manifest before erase,
writes and reads back aligned segments, verifies image SHA256, requests MCUboot
TEST swap and reboots. Bootloader verifies signed image; host checks target
version and unconfirmed state. Run RF regression, then explicitly Confirm trial.
If not confirmed, reboot/power cycle to request rollback. Do not unplug during
swap or flash writes except controlled interruption tests on lab PCBA.
If a command times out, do not blindly repeat; status/reconnect, inspect RTT and
swap state. No automatic restart or retry of a mutating command. Before marking
an incomplete upload may be abandoned/expired; restart from offset zero.
No bootloader update over USB in this version.

## Required acceptance tests (not yet run)
1. J-Link lab bootstrap, PnP immediately with 195D:9001; RTT init rc=0.
2. RF 1K and 100K regression; keyboard BLE/USB behavior unchanged.
3. Reject keyboard KDF, invalid signature, digest mismatch, wrong key, older or
   equal release, out-of-bounds, and wrong USB target.
4. Update 0.1.7.0 -> 0.1.7.1, verify unconfirmed version, RF 1K, Confirm trial,
   reboot, verify confirmed version. Rebuild unique version for each later test.
5. Separate unconfirmed update, reboot to verify rollback. Interrupt upload
   before MARK and confirm previous image still boots. Test interrupted swap
   only on a recoverable lab PCBA with J-Link access.
6. Check USB suspend/resume and disconnect during transfer; test two dongles
   (host must reject ambiguous identity). Verify prior DFU not active when RF
   starts and Radio inactive before DFU. Neither RF zero loss nor secure
   production anti-rollback is claimed without these tests.

## Bootloader Startup Fix1
The initial v0.1.7 USB Dongle did not boot on the physical PCBA. Generated
MCUboot settings showed XTAL/LFXO, while the Application used RC/SYSTEM_LFCLK.
Fix1 explicitly selects RC/SYSTEM_LFCLK for MCUboot as well and makes package
export fail unless both effective configurations match. This is a clock-only
candidate; no bootloader layout, signing key, application logic or HID protocol
change. Clock mismatch is confirmed; actual boot failure location remains to
be confirmed by J-Link/RTT or a successful PCBA retest.

Preserve the initial v0.1.7.0 through v0.1.7.10 artifacts. Use unused version
numbers for the Fix1 build and retain the existing Dongle signing key:
```bash
bash scripts/build_dongle_dfu.sh 0.1.7.11
bash scripts/build_dongle_dfu.sh 0.1.7.12
```
Check the generated MCUboot and Application .config, and both export
"GRTC/SYSTEM_LFCLK/RC verified" lines. First install the v0.1.7.11 bootstrap on
the dedicated lab Dongle under the reviewed programming procedure; a DDFU
application update cannot replace an old MCUboot. Verify USB PnP and RTT before
attempting v0.1.7.12 DDFU. Do not erase UICR or use full-chip recovery for this
clock-only change.
