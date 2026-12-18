#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
src="$root/apps/custom_usb_enum/src"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -I"$src" \
    "$src/debug_wire.c" "$root/tests/debug/test_debug_wire.c" -o "$tmp/wire"
"$tmp/wire" "$tmp/packets.bin"
python3 "$root/tools/python_hid_console_v0.6.py" --self-test
python3 - "$root/tools/python_hid_console_v0.6.py" "$tmp/packets.bin" <<'PY'
import importlib.util
import sys
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('console', sys.argv[1])
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
with open(sys.argv[2], 'rb') as f:
    raw = f.read()
decoder = mod.ReportDecoder()
records = []
for i in range(0, len(raw), 64):
    records.extend(decoder.feed(raw[i:i+64]))
assert records == [''.join(chr(97+i%26) for i in range(1024))+' [TRUNCATED]']
print('[C_PY_INTEROP] PASS (1024 bytes, 19 reports, sequence wrap)')
PY
