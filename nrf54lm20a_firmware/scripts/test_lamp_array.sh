#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/drivers/lighting" -I"$root/data/rgb" \
 "$root/drivers/lighting/chroma.c" "$root/drivers/lighting/rgb_physical_map.c" "$root/drivers/lighting/rgb_fx.c" \
 "$root/drivers/lighting/lamp_array.c" "$root/drivers/lighting/lamp_array_selftest.c" -o "$tmp/lamp"
"$tmp/lamp"
