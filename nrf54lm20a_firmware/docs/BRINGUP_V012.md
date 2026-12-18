# v0.1.2 diagnostic bring-up

Baseline: v0.1.1 commit bf4a2bada257a11637aa67e263bb3386f607bb69. User-side compile evidence on 2026-12-07: DK keyboard/dongle and custom keyboard HEX generated. Custom .config confirms nrf54lm20a/cpuapp and RTT; ELF contains v0.1.1. Custom HEX SHA-256: 5f439cb492c84a6c827aaa1ccdd1c64fc98da31eff48aa7c9a85181a3fe17283.

## v0.1.2 scope

Read-only FICR PART, VARIANT (raw hex and printable ASCII), PACKAGE if supported, Zephyr reset cause, configured DTS frequencies, matrix candidate inventory and uptime. No unique ID, keys or radio addresses are logged. Reset flags are not cleared. FICR values do not by themselves qualify the actual silicon revision. Clock values are configured, not measured. No product GPIOs are read or driven. Custom board DTS and defconfig are unchanged.

Official references:
- Nordic nRF54LM20A/B FICR: https://docs.nordicsemi.com/r/bundle/ps_nrf54lm20a/page/ficr.html-topic
- Nordic SoC revisions: https://docs.nordicsemi.com/r/bundle/comp_matrix_nrf54lm20a/page/comp/nrf54lm20a/nrf54lm20a_ic_revision_overview.html
- NCS v3.4.3 Zephyr hwinfo: https://github.com/nrfconnect/sdk-zephyr/blob/ncs-v3.4.3/drivers/hwinfo/hwinfo_nrf.c

## Compile acceptance

Use the existing v3.4.3 toolchain shell:
```bash
bash scripts/build.sh all
bash scripts/build.sh custom-keyboard
grep -E '^CONFIG_(BOARD_TARGET|SOC|RTT_CONSOLE|HWINFO|HWINFO_NRF)=' "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/.config"
strings "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.elf" | grep 'bring-up diagnostics'
sha256sum "$HOME/nrf54lm20a_build/keyboard_custom/zephyr/zephyr.hex"
```

Expected custom target: nrf54lm20a_kbd/nrf54lm20a/cpuapp. ELF should contain the v0.1.2 diagnostics banner. Full v0.1.2 compilation and runtime checks remain pending.

## Hardware gate (not passed)

Before any PCBA programming, confirm actual SoC build code against Nordic compatibility, SWDIO/SWDCLK physical continuity, SWD reference voltage, supply, regulator and oscillator population, flash/boot memory mapping, and debug protection state. Do not use erase/recover or program a production PCBA merely to obtain diagnostic logs. This release is not permission to flash. GPIO direction, diode polarity, NFC pin ownership and dongle hardware remain separate review gates.
