#!/usr/bin/env bash
# Install x1e-absentd into a mounted macOS Data volume or the running system.
# Usage: sudo tools/stage4-absentd/install-absentd.sh [DATA_ROOT]
# DATA_ROOT defaults to /; for an offline image pass the mounted Data volume path.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BIN="${X1E_ABSENTD_BIN:-$ROOT/build/stage4-absentd/x1e-absentd}"
TARGET_ROOT="${1:-/}"
TARGET_ROOT="${TARGET_ROOT%/}"
DEST="${TARGET_ROOT}/usr/local/libexec/x1e-absentd"

[ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
[ -d "${TARGET_ROOT:-/}" ] || { echo "target root not found: ${TARGET_ROOT:-/}" >&2; exit 1; }
[ -f "$BIN" ] || { echo "missing $BIN; run tools/stage4-absentd/build.sh first" >&2; exit 1; }
file "$BIN" | grep -Eq 'Mach-O 64-bit (arm64 executable|executable arm64)' || {
  echo "$BIN is not an arm64 Mach-O executable" >&2
  exit 1
}
if command -v codesign >/dev/null 2>&1; then
  codesign --force --sign - "$BIN"
  codesign --verify --strict "$BIN"
fi

install -d -o root -g wheel -m 755 "${TARGET_ROOT}/usr/local" "${TARGET_ROOT}/usr/local/libexec"
install -o root -g wheel -m 755 "$BIN" "$DEST"
chown root:wheel "$DEST"
chmod 755 "$DEST"
ls -l "$DEST"
echo "installed $DEST (root:wheel 0755)"
