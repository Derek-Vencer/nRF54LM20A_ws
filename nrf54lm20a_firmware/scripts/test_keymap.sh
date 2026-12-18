#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
cat > "$tmp/main.c" <<'EOF'
#include "profile_keymap.h"
#include <stdio.h>
int main(void) { int rc=km_selftest(); if(rc){printf("[PROFILE_KEYMAP_SELFTEST] FAIL line=%d\n",rc);return 1;} puts("[PROFILE_KEYMAP_SELFTEST] PASS");return 0; }
EOF
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/drivers/matrix" "$root/drivers/matrix/profile_keymap.c" "$root/drivers/matrix/mod_tap.c" "$root/drivers/matrix/toggle_key.c" "$root/drivers/matrix/socd.c" "$root/drivers/matrix/profile_keymap_selftest.c" "$root/drivers/matrix/matrix_filter.c" "$tmp/main.c" -o "$tmp/test"
"$tmp/test"
