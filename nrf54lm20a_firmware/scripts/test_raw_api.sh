#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
cat > "$tmp/main.c" <<'EOF'
#include "raw_api.h"
#include <stdio.h>
int main(void){int rc=raw_api_selftest();if(rc){printf("[RAW_API_SELFTEST] FAIL line=%d\n",rc);return 1;}puts("[RAW_API_SELFTEST] PASS");return 0;}
EOF
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/drivers/matrix" -I"$root/subsystems/usb_hid" "$root/drivers/matrix/profile_keymap.c" "$root/drivers/matrix/mod_tap.c" "$root/drivers/matrix/toggle_key.c" "$root/drivers/matrix/socd.c" "$root/drivers/matrix/matrix_filter.c" "$root/subsystems/usb_hid/raw_api.c" "$root/subsystems/usb_hid/raw_api_selftest.c" "$tmp/main.c" -o "$tmp/test"
"$tmp/test"
