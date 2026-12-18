#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/apps/custom_usb_enum/src" "$root/tests/factory_hold_selftest.c" -o "$tmp/factory_hold"
"$tmp/factory_hold"
