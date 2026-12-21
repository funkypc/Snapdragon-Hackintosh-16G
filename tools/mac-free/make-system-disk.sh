#!/usr/bin/env bash
# Build a Linux-authored macOS 27.3 (26C60) APFS container with macOS-DroidVM.
# Usage: tools/mac-free/make-system-disk.sh [--droidvm DIR] [--jobs N] [--clean]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DROIDVM="${DROIDVM_DIR:-$HOME/Documents/Github/xnulinux-dvm}"
JOBS="${JOBS:-$(nproc)}"
CLEAN=0

usage() {
  sed -n '2,8p' "$0"
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --droidvm)
      DROIDVM="${2:?--droidvm needs a path}"
      shift 2
      ;;
    --jobs)
      JOBS="${2:?--jobs needs a number}"
      shift 2
      ;;
    --clean)
      CLEAN=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "unknown argument: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

if [[ "$(id -u)" -eq 0 ]]; then
  echo "Run as your normal user, not root/sudo: DroidVM's disk stage handles its own sudo prompts." >&2
  exit 1
fi

if [[ ! -f "$DROIDVM/scripts/product.py" ]]; then
  echo "macOS-DroidVM checkout not found: $DROIDVM" >&2
  echo "Pass --droidvm PATH or set DROIDVM_DIR." >&2
  exit 1
fi

if [[ "$(unshare -r id -u 2>/dev/null || true)" != "0" ]]; then
  echo "Unprivileged user namespaces are required for the APFS disk build." >&2
  echo "On Ubuntu run: sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0" >&2
  shadow="$(unshare -r id -u 2>/dev/null || true)"
  if [[ -n "$shadow" ]]; then
    echo "unshare -r id -u returned: $shadow" >&2
  fi
  exit 1
fi

install -m 644 "$ROOT/tools/mac-free/configs/macos-27.3-26C60.json" \
  "$DROIDVM/configs/macos-27.3-26C60.json"
install -m 644 "$ROOT/tools/mac-free/configs/product-26c60.json" \
  "$DROIDVM/configs/product-26c60.json"

cd "$DROIDVM"

python3 scripts/macos-inputs.py \
  --profile configs/macos-27.3-26C60.json \
  --output artifacts/27.3/inventory

python3 scripts/setup-env.py sources --part install --jobs "$JOBS"

python3 scripts/product.py --product 26c60 inputs

DISK_REL="artifacts/27.3/disk"
DISK_ABS="$DROIDVM/$DISK_REL"
if [[ -e "$DISK_ABS" ]]; then
  if [[ "$CLEAN" -eq 1 ]]; then
    rm -rf "$DISK_ABS"
  else
    echo "Output already exists: $DISK_ABS" >&2
    echo "Move it aside or rerun with --clean to replace it." >&2
    exit 1
  fi
fi

python3 scripts/product.py --product 26c60 disk "$DISK_REL"

python3 - "$DISK_ABS/disk.json" <<'PY'
import json
import sys
from pathlib import Path

disk_json = Path(sys.argv[1])
info = json.loads(disk_json.read_text())
store = disk_json.parent / info["store"]
print()
print("Built:", store)
print("  container bytes:", info["bytes"])
print("  window offset:  ", info["window_offset"])
print("  X1E_ROOT_UUID =", info["system"]["uuid"])
print("  X1E_BOOT_UUID =", info["data"]["uuid"])
print()
print("Write the APFS container to the macOS partition (replace /dev/nvme0n1p6):")
print(
    f"sudo dd if='{store}' of=/dev/nvme0n1p6 bs=8M "
    f"iflag=skip_bytes,count_bytes skip={info['window_offset']} "
    f"count={info['bytes']} conv=fsync status=progress"
)
print()
print("Zero the iSC partition (replace /dev/nvme0n1p7):")
print(
    "sudo dd if=/dev/zero of=/dev/nvme0n1p7 bs=1M "
    "count=$(( $(sudo blockdev --getsize64 /dev/nvme0n1p7) / 1048576 )) "
    "conv=fsync status=progress"
)
PY
