#!/usr/bin/env bash
# Build x1e-absentd (arm64, macOS 15+ ABI) to build/stage4-absentd/x1e-absentd.
# Runs natively on macOS (Apple clang + ad-hoc codesign) or cross-compiles on Linux with a macOS SDK + ld64.lld.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$ROOT/tools/stage4-absentd/absentd.c"
OUT="$ROOT/build/stage4-absentd"
BIN="$OUT/x1e-absentd"
COMMON=(-Os -Wall -Wextra -Werror -fblocks)
mkdir -p "$OUT"

if [[ "$(uname -s)" == "Darwin" ]]; then
  SDK="${MACOS_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
  [[ -d "$SDK" ]] || { echo "macOS SDK not found: $SDK" >&2; exit 1; }
  /usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" "${COMMON[@]}" \
    -framework CoreFoundation -o "$BIN" "$SRC"
  codesign --force --sign - --timestamp=none "$BIN"
  codesign --verify --strict "$BIN"
else
  SDK="${MACOS_SDK:-$HOME/Documents/Github/xnulinux-dvm/toolchains/sdks/MacOSX26.1.sdk}"
  [[ -d "$SDK" ]] || { echo "macOS SDK not found: $SDK (set MACOS_SDK)" >&2; exit 1; }
  /usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -fuse-ld=lld "${COMMON[@]}" \
    -framework CoreFoundation -o "$BIN" "$SRC"
fi
file "$BIN" | grep -Eq 'Mach-O 64-bit (arm64 executable|executable arm64)'
file "$BIN"
