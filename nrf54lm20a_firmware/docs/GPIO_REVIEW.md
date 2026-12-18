# nRF54LM20A keyboard GPIO review (v0.1.1)

Status: schematic cross-check only; not a verified production pinout. No GPIO direction, pull, drive strength, pinmux or matrix scan is activated in this release. Raw hardware documents are not stored in this public repository.

The USB main-board MCU sheet and the US key matrix sheet identify 17 R nets (R0–R16) and 8 S nets (S0–S7). The following mappings were transcribed from the main-board module symbol and cross-checked against its named signal connections. R/S names are schematic net names, not an assumption about logical row/column orientation.

| Matrix net | SoC GPIO | Module symbol pin |
| --- | --- | ---: |
| R0 | P1.01 | 55 |
| R1 | P1.02 | 56 |
| R2 | P1.06 | 57 |
| R3 | P1.04 | 58 |
| R4 | P1.03 | 59 |
| R5 | P1.30 | 60 |
| R6 | P1.29 | 63 |
| R7 | P1.05 | 2 |
| R8 | P1.07 | 3 |
| R9 | P1.08 | 4 |
| R10 | P1.09 | 5 |
| R11 | P1.28 | 6 |
| R12 | P1.18 | 13 |
| R13 | P1.17 | 14 |
| R14 | P1.16 | 15 |
| R15 | P1.15 | 16 |
| R16 | P1.10 | 17 |
| S0 | P2.01 | 73 |
| S1 | P2.02 | 72 |
| S2 | P2.03 | 71 |
| S3 | P2.04 | 70 |
| S4 | P2.05 | 69 |
| S5 | P2.06 | 68 |
| S6 | P2.07 | 67 |
| S7 | P2.08 | 66 |

**Review sources:** Wired USB main-board schematic V1.1 (sheet 4); US Key Matrix SCH V1.2 (sheet 2); GSKY Pro Module SCH V1.1 (sheet 2). Check against the actual board revision and connector routing before enabling pins.

Blocking checks:
- R0/R1 are on NFC-capable pins P1.01/P1.02. Confirm SoC pin ownership and NFC-as-GPIO configuration before using them; no UICR change is authorized by this release.
- Main-board MCU symbol labels pins 27/28 SWDIO/SWDCLK, while connected net labels appear swapped. Verify pad-to-header continuity against actual module and PCB before connecting a probe. Do not infer a hardware defect from the drawing alone.
- Verify matrix diode orientation, active polarity, idle state, connector continuity and PCB revision; 17×8 is an electrical matrix dimension, not the number of fitted keys.
- Module schematic shows 32 MHz and 32.768 kHz crystals with external capacitors, and a DC/DC inductor. Validate component population, startup, power and silicon revision before flashing.
- No assumptions about wireless power circuitry, charger, mode switch, LCD, RGB, or actual dongle SoC have been made. Review those separately.
