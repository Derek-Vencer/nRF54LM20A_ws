#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/drivers/lighting" \
 "$root/drivers/lighting/chroma.c" "$root/drivers/lighting/chroma_selftest.c" -o "$tmp/test"
"$tmp/test"
fx_test() {
  "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/drivers/lighting" -I"$tmp" \
   "$root/drivers/lighting/chroma.c" "$root/drivers/lighting/rgb_physical_map.c" "$root/drivers/lighting/rgb_fx.c" "$root/drivers/lighting/rgb_fx_selftest.c" -o "$tmp/fx"
  "$tmp/fx"
}
python3 "$root/scripts/gen_rgb_physical_map.py" --fixture - "$tmp/rgb_physical_map_data.h"
fx_test
python3 "$root/scripts/gen_rgb_physical_map.py" "$root/data/rgb/nRF54LM20A_RGB_Physical_Map_v1.0.json" "$tmp/rgb_physical_map_data.h"
cmp "$tmp/rgb_physical_map_data.h" "$root/data/rgb/rgb_physical_map_data.h"
fx_test
