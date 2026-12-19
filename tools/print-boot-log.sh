#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-/tmp/xnu.log}"

sudo "$ROOT/tools/fetch-xnu-log.sh" "$OUT"

echo
echo "=== session / workspace ==="
grep -niE '\[x1e-(exec|exit)\].*(Dock|Finder|SystemUIServer|loginwindow|WindowServer|Workspace)' "$OUT" | tail -n 120 || true
grep -niE 'Dock|Finder|SystemUIServer|Workspace|MiniBuddy|LaunchServices|libLaunchServices' "$OUT" | tail -n 120 || true

echo
echo "=== dyld / cryptex / crashes ==="
grep -niE 'dyld.*(Library not loaded|image not found|Symbol not found)|cryptex|Cryptexes|code signature|assert|abort|EXC_' "$OUT" | tail -n 140 || true

echo
echo "=== graphics ==="
grep -niE 'XnuDisplay: (diag@|swap|frame|set_matrix|hardware started)|XnuCpuMetal|XCM |xm2v|MetalContext' "$OUT" | tail -n 120 || true

echo
echo "=== log tail ==="
tail -n "${2:-160}" "$OUT"
