#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/subsystems/platform" "$root/subsystems/platform/platform_policy.c" \
    "$root/subsystems/platform/platform_selftest.c" "$root/tests/platform/platform_host_main.c" \
    "$root/subsystems/platform/gpio_input_filter.c" \
    -o "$tmp/platform_test"
"$tmp/platform_test"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 \
    -I"$root/apps/custom_usb_enum/src" "$root/tests/platform/wireless_power_host_main.c" \
    -o "$tmp/wireless_power_test"
"$tmp/wireless_power_test"
