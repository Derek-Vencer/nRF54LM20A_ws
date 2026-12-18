# v0.3.0.4 JP_WIRELESS full USB bench

The full role uses the reviewed JP reference keymap/encoder files from the
v0.2.5.31 bench and the same 17R x 8S scan GPIO. The hardware strap is still
reported separately; for this bench the active layout is explicitly JP.
Only USB-mode switch + validated VBUS enables matrix/encoder services.
BLE/RF, LCD and RGB boost are not enabled. No charge enable, QON or PWR_CTRL
output is added. LED channel mapping and shared boost checks are still required.
Do not use an unreviewed private encoder overlay or keymap.

Build in the existing NCS v3.4.3 shell with the same authorized USB settings,
private JP map/encoder overlay and separate Wireless signing key as before:

```sh
export NRF54LM20A_WIRELESS_INPUT_TEST_ENABLE=1
export NRF54LM20A_WIRELESS_POWER_TEST_ENABLE=1
export NRF54LM20A_WIRELESS_FULL_TEST_ENABLE=1
export NRF54LM20A_WIRELESS_RGB_TEST_ENABLE=0
bash scripts/test_dfu_build_role.sh
bash scripts/test_platform.sh
bash scripts/build.sh JP_WIRELESS
bash scripts/export_release.sh JP_WIRELESS
```

DFU compatibility: same boot/slot geometry, key, and manifest ID
0x57444631 as 0.3.0.3. The full keyboard storage owner mounts ZMS once and
reads that manifest. No partition format / migration or automatic confirmation.
Switch to USB mode and release keys before DFU. Use Test App v0.1.31,
which reads FA 02 CAP v1 (SKU, full keyboard, RGB flags) rather than inferring
capabilities from product string. After trial boot verify keymap, reports and
DFU status before confirming. Do not load a wired KDF.

Power diagnostics: use J-Link RTT with USB connected first; observe
WIRELESS_SUPPLY, USB_EDGE and PATH. With Wireless switch selected, USB removal
should transition intent to BATTERY_REQUEST only if sampled VBUS rises and
the MCU stays powered. A stopped stream is not proof of battery operation.
Measure VBAT, VOUT, VOUT1, PWR_EN and VCC_1.9V with qualified equipment before
attempting the independent supply test. Actual supply source remains unverified.
Keep charging disabled; do not override hardware controls. RGB verification
is intentionally blocked by NRF54LM20A_WIRELESS_RGB_TEST_ENABLE.
