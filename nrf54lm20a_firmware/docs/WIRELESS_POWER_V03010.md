# v0.3.0.10 — Battery Power Pre-initialization Fix (bench)

Base: 630da2d0e7ace54fe6c914dbe76e134111cffde8 (v0.3.0.9).

- JP_WIRELESS only: while the physical switch is in USB and external VBUS is validated, verify charger CE inhibit, read U6, set normal BATFET mode and explicitly disable the I2C watchdog. No charge voltage/current, NTC, QON, OTG, ship mode, LCD or radio commands. Do not enable charging.
- Use recent validated U6 path state to assert PWR_CTRL on the validated Wireless switch position, before application quiesce; keep the existing hold across VBUS debounce.
- U8 (BQ27427, 7-bit address 0x55): explicit 100 kHz bus, clock stretching enabled and 6000 us timeout, at least 100 us between transactions. NCS v3.4.3 already defaults clock stretching on, so the previous -EIO cause is NOT established.
- USB-mode-only Control query writes and readbacks: DEVICE_TYPE (expected 0x0427), CONTROL_STATUS, FW_VERSION, DM_CODE, CHEM_ID. Read VOLT, FLAGS, AVG_CURRENT, SOC as one diagnostic sample. Retry a failed preflight on the next 2 s poll. Print SDA/SCL levels and failed transaction stage on RTT.
- USB_READY means I2C query/readback succeeded, NOT that the gauge has been calibrated or that battery power is proven. Flags, reported SOC and current remain raw/unqualified. No chemistry, capacity, termination, unseal, CFGUPDATE, reset or other pack-specific writes without approved battery/gauge parameters. U8 is not the U6 power-path controller.
- Preserve existing signed DFU build, settings and input/radio gates. No original hardware documentation included.
- Host policy test: `cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -I apps/custom_usb_enum/src tests/platform/wireless_power_host_main.c -o /tmp/wl_policy && /tmp/wl_policy`. Target build and physical operation must be verified on the NCS v3.4.3 workspace.
- Bench: boot in USB; capture U6_INIT and U8_INIT. Verify U6 ready=1, watchdog_cfg=0; U8 DEVICE_TYPE readback=0x0427 and USB_READY=1. If U8 -EIO persists, inspect REGIN/VDD and SDA/SCL at U8, including ACK and SCL stretching. Keep J-Link connected independently. Switch to Wireless; confirm POWER_HOLD active=1 before unplug, then monitor BATTERY_ALIVE for at least 60 s without reset; verify actual U6 SYS, PWR_EN and MCU rail voltages. BATTERY_CANDIDATE is not proof of battery current. Repeat 10 times after stable initial test.
- References: TI BQ25620 SLUSEG2D (REG16/REG18); TI BQ27427 SLUUCD5B sections 3.3, 3.4 and 5.1.
