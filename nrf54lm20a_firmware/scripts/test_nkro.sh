#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -I"$root/apps/custom_usb_enum/src" "$root/tests/nkro_selftest.c" -o "$tmp/nkro"
"$tmp/nkro"
