#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/subsystems/dfu" \
 "$root/subsystems/dfu/dfu_policy.c" "$root/subsystems/dfu/dfu_selftest.c" \
 "$root/subsystems/dfu/dfu_package.c" "$root/subsystems/dfu/dfu_package_selftest.c" -o "$tmp/test"
"$tmp/test"
