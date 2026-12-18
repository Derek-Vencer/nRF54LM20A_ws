#!/usr/bin/env bash
# Check the tracked working tree without repeating the retired customer name.
set -euo pipefail
root="$(git -C "$(dirname -- "${BASH_SOURCE[0]}")" rev-parse --show-toplevel)"
cd "$root"
retired="$(printf '\143\154\141\165\144\151\141')"
# Use a complete list (no early exit from a pipeline with pipefail).
paths="$(git ls-files)"
if printf '%s\n' "$paths" | grep -iF "$retired" >/dev/null; then
    echo "[NAME_AUDIT] FAIL: retired name in tracked path" >&2
    exit 1
fi
rc=0
git grep -iI -F -q "$retired" -- . || rc=$?
case "$rc" in
    0) echo "[NAME_AUDIT] FAIL: retired name in tracked text" >&2; exit 1 ;;
    1) echo "[NAME_AUDIT] PASS (tracked paths and text only)" ;;
    *) echo "[NAME_AUDIT] ERROR: git grep failed ($rc)" >&2; exit "$rc" ;;
esac
