# nRF54LM20A development gates

Project: USB + Bluetooth LE + proprietary 2.4 GHz gaming keyboard.

| Gate | Scope | Acceptance |
| --- | --- | --- |
| 1 | SDK setup and DK smoke build | Both apps build; SDK and toolchain versions recorded |
| 2 | Hardware review and custom BSP | Confirm actual silicon revision, connector nets, GPIO mapping, clock and power configuration, dongle SoC |
| 3 | Key matrix and debounce | Validate every key press/release, ghosting and latency |
| 4 | USB HID | Enumerate through actual hub; verify negotiated speed, report descriptors, NKRO, then polling rates |
| 5 | BLE HID | Pairing, bonded reconnect, host interoperability |
| 6 | 2.4 GHz | ESB candidate, paired keyboard/dongle, ACK/retry, security and interference tests |
| 7 | Three-mode manager | No stuck keys, no unintended duplicate reports, robust transitions |
| 8 | RGB/LCD/encoders | Nonblocking peripheral updates, electrical and timing validation |
| 9 | Power and DFU | Sleep/wake, battery/charger design, signed update and recovery |
| 10 | Performance and compliance | End-to-end latency, jitter, range, EMI and production qualification |

Hardware documents are not embedded in this starter. Actual custom board definitions remain to be created after review. The 8 kHz USB/RF targets are design candidates, not proven performance claims.
