#!/usr/bin/env bash
# Export the locally signed outputs; no signing keys, no Git operations.
set -euo pipefail
app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}"
release_root="${NRF54LM20A_RELEASE_ROOT:-$app/../Release}"
version="${NRF54LM20A_DFU_TEST_VERSION:-$(cat "$app/VERSION.txt")}"
if [[ "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then
    [[ "${1:-both}" == JP_WIRELESS ]] || { echo "PTX export requires JP_WIRELESS"; exit 2; }
    version="${NRF54LM20A_DFU_TEST_VERSION:-0.3.0.49}"
    [[ "$version" == 0.3.0.49 ]] || { echo "PTX performance profile requires v0.3.0.49"; exit 2; }
fi
case "${1:-both}" in
    JP_WIRE) roles=(JP_WIRE);;
    JP_WIRELESS) roles=(JP_WIRELESS);;
    both) roles=(JP_WIRE JP_WIRELESS);;
    *) echo "Usage: bash scripts/export_release.sh [JP_WIRE|JP_WIRELESS|both]" >&2; exit 2;;
esac
# Validate all inputs before copying any.
for sku in "${roles[@]}"; do
    build="$sku"
    [[ "$sku" != JP_WIRELESS ]] || build=JP_WIRELESS_GPIO_DEBUG
    if [[ "$sku" == JP_WIRELESS && "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then build=JP_WIRELESS_RF_PTX_V049_DEBUG; fi
    for name in "bootstrap_v$version.hex" "keyboard_v$version.kdf"; do
        test -s "$out/$build/usb_dfu/$name" || { echo "Missing: $out/$build/usb_dfu/$name" >&2; exit 1; }
    done
done
for sku in "${roles[@]}"; do
    build="$sku"
    [[ "$sku" != JP_WIRELESS ]] || build=JP_WIRELESS_GPIO_DEBUG
    if [[ "$sku" == JP_WIRELESS && "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then build=JP_WIRELESS_RF_PTX_V049_DEBUG; fi
    dest="$release_root/v$version/$sku"
    mkdir -p "$dest"
    if [[ "${NRF54LM20A_RF_PTX_TEST_ENABLE:-0}" == 1 ]]; then
        for name in "bootstrap_v$version.hex" "keyboard_v$version.kdf"; do
            if [[ -e "$dest/$name" ]] && ! cmp -s "$out/$build/usb_dfu/$name" "$dest/$name"; then
                echo "Release exists with different bytes: $dest/$name; archive it before export" >&2; exit 1
            fi
        done
    fi
    cp -- "$out/$build/usb_dfu/bootstrap_v$version.hex" "$out/$build/usb_dfu/keyboard_v$version.kdf" "$dest/"
    (cd "$dest"; sha256sum "bootstrap_v$version.hex" "keyboard_v$version.kdf" > SHA256SUMS.txt)
    echo "Release: $dest"
done
