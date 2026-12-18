# v0.2.5.1: dedicated custom USB enumeration lab

## Baseline evidence and root cause

User reported all nine v0.2.5 HEX outputs on 2026-12-07 (keyboard DK 166K, custom keyboard 153K, dongle DK 98K, USB 1k 213K, USB 8k 214K, BLE DK 527K, RF PTX 143K, RF PRX 140K, bridge 242K). Baseline bbf5fd48ba7756ecf6c795a162a0637e355efa17. Custom SHA-256 9f7f7b2043e6572b6974f9de41685cc4ef307c48cdc12808ead4d08cbecbe9ae. DFU self-test strings are present; these are not execution evidence. User reported no USB identification after programming a board; actual file/board/programmer and RTT execution remain to be confirmed.

The existing keyboard_custom is a diagnostic image. Its base DTS disables usbhs and usbhs_bc12, its prj.conf does not enable USB_DEVICE_STACK_NEXT or HID, and common/bringup.c explicitly asserts USB disabled. Keyboard main executes self-tests/heartbeat only. No enumeration is expected; this is not evidence of a DFU regression. The independent usb_dk and usb_dk_8k are DK-specific, not product images. Do not flash those to nRF54LM20A.

## Separate target

- custom-usb-enum builds apps/custom_usb_enum for nrf54lm20a_kbd/nrf54lm20a/cpuapp, output keyboard_custom_usb_enum; does not change base DTS, board defconfig, bring-up guard, existing keyboard or nine-target regression.
- Dedicated app overlay enables only usbhs with zephyr_udc0 label and vregusb, following the official DK DTS. No BC1.2, product GPIO, UART, matrix, RF, RGB, LCD, DFU or bootloader activation. Uses USB device-next/DWC2 and existing 29-byte report descriptor. FS only initially (disable HS chirp and select full-speed stack), 1000 us requested interval. All-zero release reports only; not a functioning keyboard, not 8 kHz validation.
- RTT messages distinguish device readiness, descriptor/config registration, init return, VBUS_READY/REMOVED, reset, configuration, suspend/resume and error. Wait for actual hardware VBUS_READY event; no forced register access or bypass of VBUS qualification. Set SDK VBUS ready wait timeout to 1500 ms. USB callback counts are not proof of successful host delivery. Initial/idle all-release submissions only after configuration.
- The default compile test contains zero VID/PID and lab_enable=0; it does not call usbd_init/enable, but its device tree permits USB drivers and is NOT a flash candidate until reviewed. Explicit NRF54LM20A_USB_TEST_ENABLE=1 requires nonzero authorized VID/PID and reviewed even bus-powered downstream function mA declaration (2..500). This descriptor does not enforce current limits. Do not use a self-powered or bus-powered declaration without verifying the actual design and total hub current budget. No default allocated IDs or power budget invented.
- No actual NCS build or runtime result claimed for this new app. No programming action is performed by the scripts. This branch is an isolated bring-up candidate, not product firmware.

## Verification before any programming

Confirm actual hardware revision and MCU, debug wiring and FICR, 1.9 V rail, USB VBUS/decoupling, upstream hub and downstream DP/DM path, hub supply/configuration, power draw and authorized IDs. Preserve a known recovery path and current image/metadata, verify actual HEX load address/reset/bootloader layout; do not erase UICR, calibration, keys, or other firmware. Capture existing v0.2.5 RTT boot and heartbeat. Review the actual USB power path and use an analyzer/current-limited test fixture as appropriate.

Private schematic reviewed: wired main-board USB schematic V1.1 sheets 3 and 4 and GSKY module schematic V1.1 sheet 2. The wired board places the keyboard behind an independent USB hub. If hub enumeration fails, debug upstream and power first; if the hub enumerates but the keyboard does not, distinguish firmware initialization, hardware VBUS/clock and downstream signal path. No raw documents or proprietary pin mapping published here.

```bash
# Compile only; do not flash this default image.
bash scripts/test_matrix.sh
bash scripts/build.sh custom-usb-enum
out="$HOME/nrf54lm20a_build/keyboard_custom_usb_enum/zephyr"
grep -E '^CONFIG_(BOARD_TARGET|USB_DEVICE_STACK_NEXT|UDC_DWC2|USBD_HID_SUPPORT|USBD_MAX_SPEED_FULL|REGULATOR_NRF_VREGUSB|RTT_CONSOLE)=' "$out/.config"
sha256sum "$out/zephyr.hex"
```

After hardware review and authorized lab VID/PID/power allocation, set those explicit environment values and NRF54LM20A_USB_TEST_ENABLE=1 to generate a separate enabled candidate. Use a separate NRF54LM20A_BUILD_ROOT to preserve the compile-only output. Revalidate artifacts before a controlled programming decision. Capture host device tree and RTT. If no VBUS_READY, investigate regulator input and qualification; if enabled but no RESET, check hub downstream connection; if reset but no CONFIGURATION, inspect descriptor exchanges and Windows error; if configuration and HID ready, enumeration is demonstrated but actual matrix input is still unavailable.

Exact SDK sources reviewed: ncs-v3.4.3 official nrf54lm20dk board common DTS, drivers/usb/udc/Kconfig.dwc2, drivers/usb/udc/udc_dwc2_nrf_usbhs_nrf54l.h, drivers/regulator/regulator_nrf_vregusb.c, subsys/usb/device_next/Kconfig. No SDK modification.
