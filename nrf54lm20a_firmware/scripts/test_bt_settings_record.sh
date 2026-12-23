#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/subsystems/ble_hid" "$root/subsystems/ble_hid/bt_settings_record.c" \
    "$root/tests/platform/bt_settings_record_host_main.c" -o "$tmp/bt_settings"
"$tmp/bt_settings"
