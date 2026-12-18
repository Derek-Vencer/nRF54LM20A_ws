#!/usr/bin/env bash
# Export the locally signed outputs; no signing keys, no Git operations.
set -euo pipefail
app="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
out="${NRF54LM20A_BUILD_ROOT:-$HOME/nrf54lm20a_build}"
release_root="${NRF54LM20A_RELEASE_ROOT:-$app/../Release}"
version="$(cat "$app/VERSION.txt")"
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
    for name in "bootstrap_v$version.hex" "keyboard_v$version.kdf"; do
        test -s "$out/$build/usb_dfu/$name" || { echo "Missing: $out/$build/usb_dfu/$name" >&2; exit 1; }
    done
done
for sku in "${roles[@]}"; do
    build="$sku"
    [[ "$sku" != JP_WIRELESS ]] || build=JP_WIRELESS_GPIO_DEBUG
    dest="$release_root/v$version/$sku"
    mkdir -p "$dest"
    cp -- "$out/$build/usb_dfu/bootstrap_v$version.hex" "$out/$build/usb_dfu/keyboard_v$version.kdf" "$dest/"
    (cd "$dest"; sha256sum "bootstrap_v$version.hex" "keyboard_v$version.kdf" > SHA256SUMS.txt)
    echo "Release: $dest"
done
