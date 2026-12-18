# v0.2.5.3 neutral naming migration

User requested removal of the retired customer project name from future versions. All 103 prior tracked paths and UTF-8 source/document files in this new tree were inspected and transformed as needed. The neutral display name is nRF54LM20A; lower-case program symbols use nrf54lm20a_, constants use NRF54LM20A_, and custom board identifiers use nrf54lm20a_kbd. App directory is nrf54lm20a_firmware; the SDK target is nrf54lm20a_kbd/nrf54lm20a/cpuapp. Existing official DK board target and actual SoC identifiers stay unchanged.

USB lab manufacturer: nRF54LM20A Lab; product: nRF54LM20A USB Enum Lab; interface: nRF54LM20A Custom USB Enumeration. BLE lab advertising/device and manufacturer strings also neutralized. USB lab bcdDevice 0x0253 distinguishes the new descriptor revision. Prior VID 0x195D/PID 0x9000, report descriptor bytes, class triple 00/00/00, FS and HS 1000 us endpoint intervals, hardware guards and no real key input remain unchanged. USB power/enable remain explicit build parameters. No new hardware activation, peripheral assignment, key mapping, or latency change.

New build variable names: NRF54LM20A_USB_TEST_ENABLE, NRF54LM20A_USB_VID, NRF54LM20A_USB_PID, NRF54LM20A_USB_POWER_MA, NRF54LM20A_BUILD_ROOT and NRF54LM20A_SDK_ROOT. New default output root: ~/nrf54lm20a_build. Existing build targets and independent NCS v3.4.3 workspace retained. Previously built HEX files and old local output directories are not changed or removed. Old variables are not accepted as aliases: use the new names.

```bash
cd "$(git rev-parse --show-toplevel)/nrf54lm20a_firmware"
bash scripts/check_neutral_names.sh
bash scripts/test_matrix.sh

export NRF54LM20A_USB_TEST_ENABLE=1
export NRF54LM20A_USB_VID=0x195D
export NRF54LM20A_USB_PID=0x9000
export NRF54LM20A_USB_POWER_MA=100
export NRF54LM20A_BUILD_ROOT="$HOME/nrf54lm20a_build_v0253"

bash scripts/build.sh custom-usb-enum && bash scripts/build.sh custom-usb-hs
```

The earlier 100 mA descriptor is a lab declaration, not current measurement or protection. Keep the previous known-good image and recovery access. Verify physical FS descriptor correction and HS negotiation separately, then test actual report delivery. All 38 portable test source/header blobs were matched to the new tree, and all thirteen integrated native C11 tests passed with -Wall -Wextra -Werror -pedantic -O2 and again with UBSan. The tracked-tree name-audit script was tested with clean, mixed-case text, and retired-path fixtures; expected pass/fail results were observed. All NCS target builds and physical enumeration of the renamed tree remain pending. No new target execution or hardware result is claimed by this change.

Privacy scope: this is a new forward-only branch, not removal of the retired name from Git history, old branches, existing repository URL, user local clone directory, untracked files, caches, or previously built images. To remove the public repository name, a repository administrator must rename it separately and update local remotes; consider private visibility if customer confidentiality requires it. No repository rename, deletion, force push or history rewrite was performed. Prior documentation examples are neutralized; they are not verbatim captures of the previous USB string descriptors. The tracked-tree name audit intentionally excludes Git metadata and untracked files.
