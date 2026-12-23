#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/apps/custom_usb_enum/src" "$root/tests/platform/power_telemetry_host_main.c" -o "$tmp/power"
"$tmp/power"
