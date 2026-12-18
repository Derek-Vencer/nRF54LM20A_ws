#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic \
    -I"$root/drivers/matrix" -I"$root/subsystems/usb_hid" \
    "$root/drivers/matrix/profile_keymap.c" "$root/drivers/matrix/mod_tap.c" "$root/drivers/matrix/toggle_key.c" "$root/drivers/matrix/socd.c" "$root/drivers/matrix/matrix_filter.c" \
    "$root/drivers/matrix/keymap_store.c" "$root/drivers/matrix/encoder_remap.c" \
    "$root/subsystems/usb_hid/raw_api.c" "$root/drivers/matrix/profile_controls_selftest.c" \
    -o "$tmp/test"
"$tmp/test"
