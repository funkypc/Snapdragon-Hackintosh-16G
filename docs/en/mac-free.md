# Installing without an Apple Silicon Mac

[简体中文](../zh-CN/mac-free.md) · [繁體中文](../zh-TW/mac-free.md) · **English**

This fork's goal is to make the Snapdragon Hackintosh bring-up work without an Apple Silicon Mac. The 27.3 (26C60) system disk is built on the Yoga's Linux with [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), the kernel and trust cache are built on Linux, and the native Adreno Metal bundle can be built by GitHub Actions. The booted Yoga itself is then used for the remaining macOS-side steps.

This path was measured on a Yoga Slim 7x (83ED) running Ubuntu 26.04 and macOS 27.3 (26C60). No separate Mac was used.

## What changes from the standard install guide

- The **system disk in [step 4.2](install.md#42-system-disk-made-on-an-apple-silicon-mac)** is replaced by DroidVM's Linux `product.py disk` stage. Steps 4.3 and 6–7 are unchanged.
- DroidVM puts the **xART** volume inside the same APFS container as System and Data. The kernel only finds it when the containing partition has the iSC partition type, so after writing the DroidVM container the APFS partition uses GPT type `69646961-6700-11AA-AA11-00306543ECAC` (`Apple APFS Pre-Boot`). The iSC partition is still created as in step 3 and is zero-filled; only its last 1 MiB is used for the kernel log ring.
- Build the trust cache from the **same 27.3 26C60 IPSW** as before. `tools/stage1-kc/build-kc-x1e.sh` runs entirely on Linux.
- The native Metal bundle can be built by the GitHub Actions workflow [`.github/workflows/native-metal.yml`](../../.github/workflows/native-metal.yml) and downloaded as an artifact; no local Mac is needed. The workflow uses the configured `xcode-27` macOS runner.
- Optional macOS-only helpers from step 8 (audio HAL, video daemon, `x1e-dp0d`, Bluetooth tool) can be run on the **booted Yoga's macOS** instead of a second Mac.

## Prerequisites

- An aarch64 Linux install (Ubuntu 26.04 was measured) with `python3`, `git`, `make`, `clang` and the DroidVM prerequisites.
- At least **60 GiB free** on the filesystem that holds DroidVM's `artifacts/` (the inputs download is about 14 GiB; the sparse 48 GiB container occupies about 21 GiB on disk).
- A [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) checkout at `~/Documents/Github/xnulinux-dvm` (or pass `--droidvm PATH`).
- A `UniversalMac_27.3_26C60_Restore.ipsw` for the trust cache step (`25,970,289,534` bytes).

Unprivileged user namespaces must work. Run the disk build as your normal user, **not** with `sudo`; DroidVM handles its own sudo prompts:

```bash
unshare -r id -u   # must print 0
```

If it fails, allow unprivileged user namespaces for the build (this resets on reboot):

```bash
sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0
unshare -r id -u
```

## 1. Build the APFS container on Linux

From the repository root:

```bash
tools/mac-free/make-system-disk.sh --jobs "$(nproc)"
```

The script copies the two pinned 26C60 configs from `tools/mac-free/configs/` into the DroidVM checkout and runs:

```bash
python3 scripts/macos-inputs.py --profile configs/macos-27.3-26C60.json --output artifacts/27.3/inventory
python3 scripts/setup-env.py sources --part install --jobs <N>
python3 scripts/product.py --product 26c60 inputs
python3 scripts/product.py --product 26c60 disk artifacts/27.3/disk
```

If `artifacts/27.3/disk` already exists, the script stops safely; rerun with `--clean` to replace it.

Measured output for this profile:

| Field | Value |
| --- | ---: |
| `bytes` | `51539607552` (48 GiB) |
| `window_offset` | `1581056` |
| `data-store.img` on disk | ~21 GiB (sparse, 49 GiB apparent) |
| `disk.json` | system/data/volume-group UUIDs |

Always read the actual values from `artifacts/27.3/disk/disk.json`; the script also prints them.

## 2. Write the APFS container and zero the iSC partition

Confirm the partition numbers first. The example below uses `p6` = macOS/APFS and `p7` = 501 MiB iSC:

```bash
lsblk -o NAME,SIZE,PARTTYPENAME,PARTLABEL /dev/nvme0n1
sudo sgdisk --backup="/root/gpt-before-mac-free-$(date +%Y%m%d-%H%M%S).bin" /dev/nvme0n1
```

From `~/Documents/Github/xnulinux-dvm/artifacts/27.3/disk`:

```bash
sudo dd if=data-store.img of=/dev/nvme0n1p6 bs=8M iflag=skip_bytes,count_bytes \
  skip=1581056 count=51539607552 conv=fsync status=progress
sync
sudo blockdev --flushbufs /dev/nvme0n1p6

sudo dd if=/dev/zero of=/dev/nvme0n1p7 bs=1M \
  count=$(( $(sudo blockdev --getsize64 /dev/nvme0n1p7) / 1048576 )) conv=fsync status=progress
sync
```

Then set the GPT type on the **APFS** partition to the iSC hint required by the single-container layout:

```bash
sudo sgdisk --typecode=6:69646961-6700-11AA-AA11-00306543ECAC /dev/nvme0n1
sudo partprobe /dev/nvme0n1
```

This differs from step 3 of the standard guide, where p6 keeps the plain Apple APFS type. Back up the GPT before changing it. To revert, set the type back to `7C3457EF-0000-11AA-AA11-00306543ECAC`.

## 3. Fill the machine config and continue

```bash
cd ~/Snapdragon-Hackintosh
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
```

In `config/machine.env`:

- `X1E_ROOT_UUID` = the `system.uuid` from `disk.json`
- `X1E_BOOT_UUID` = the `data.uuid` from `disk.json` (Data volume group UUID)

Then continue with the standard [step 6](install.md#6-build-the-bootloader-and-kernel) and [step 7](install.md#7-deploy-and-boot): build the trust cache from the same 26C60 IPSW, build the kernel collection, deploy to the ESP, and boot the `macos-safe` entry first.

## 4. First boot and Data staging

A fresh DroidVM container has no local user, autologin or Setup Assistant completion state. The verified path stages these into `data-store.img` before writing the image, using DroidVM's `stage-gpu-plugin.py` and xnulinux's `gui-user.py`. A CPU Metal bundle is needed for the first desktop session:

```bash
mkdir -p ~/x1e-gpu && cd ~/x1e-gpu
curl -fLO https://github.com/AFK-surf/xnulinux/releases/download/v2026.12.7/SHA256SUMS
curl -fLO https://github.com/AFK-surf/xnulinux/releases/download/v2026.12.7/XnuCpuMetal.bundle.tar.gz
sha256sum -c SHA256SUMS --ignore-missing
tar xzf XnuCpuMetal.bundle.tar.gz
```

Create the account and boot-time home job (replace the sample `user`/`user` credentials consistently in this and the later commands):

```bash
cd ~/Documents/Github/xnulinux-dvm
sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --user user:user \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

DroidVM's `--user` creates the account but not the per-user files that let `loginwindow` skip MiniBuddy. Populate them from the System volume's User Template:

```bash
(
  set -euo pipefail
  cd ~/Documents/Github/xnulinux-dvm
  STORE="$PWD/artifacts/27.3/disk/data-store.img"
  OFFSET=1581056
  SIZE=51539607552

  curl -fsSL https://raw.githubusercontent.com/AFK-surf/xnulinux/main/tools/hosted/gui-user.py -o /tmp/gui-user.py
  sed -i 's/root, template = sys.argv\[1:2\]/root, template = sys.argv[1:3]/' /tmp/gui-user.py

  sudo insmod sources/linux-apfs-rw/apfs.ko 2>/dev/null || true
  sudo mkdir -p /mnt/x1e-sys /mnt/x1e-data
  sudo rm -rf /tmp/x1e-template
  sudo mkdir -p '/tmp/x1e-template/System/Library/CoreServices'

  SYSLOOP=$(sudo losetup --find --show --read-only --offset "$OFFSET" --sizelimit "$SIZE" "$STORE")
  sudo mount -t apfs -o ro,vol=0 "$SYSLOOP" /mnt/x1e-sys
  sudo cp -a '/mnt/x1e-sys/System/Library/User Template' '/tmp/x1e-template/System/Library/User Template'
  sudo cp -a /mnt/x1e-sys/System/Library/CoreServices/SystemVersion.plist \
    /tmp/x1e-template/System/Library/CoreServices/SystemVersion.plist
  sudo umount /mnt/x1e-sys
  sudo losetup -d "$SYSLOOP"

  DLOOP=$(sudo losetup --find --show --offset "$OFFSET" --sizelimit "$SIZE" "$STORE")
  sudo mount -t apfs -o readwrite,vol=1 "$DLOOP" /mnt/x1e-data
  sudo python3 /tmp/gui-user.py /mnt/x1e-data \
    '/tmp/x1e-template/System/Library/User Template' user user 501
  sync
  sudo umount /mnt/x1e-data
  sudo losetup -d "$DLOOP"
)
```

Create the autologin files and stage them:

```bash
python3 - <<'PY'
import plistlib
pw = b'user\0'
pw += b'\0' * (-len(pw) % 12)
key = bytes([0x7D, 0x89, 0x52, 0x23, 0xD2, 0xBC, 0xDD, 0xEA, 0xA3, 0xB9, 0x1F])
open('/tmp/kcpassword', 'wb').write(bytes(c ^ key[i % len(key)] for i, c in enumerate(pw)))
with open('/tmp/loginwindow.plist', 'wb') as f:
    plistlib.dump({'autoLoginUser': 'user', 'autoLoginUserUID': 501, 'GuestEnabled': False}, f, fmt=plistlib.FMT_XML)
PY

cd ~/Documents/Github/xnulinux-dvm
sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --file /tmp/kcpassword:../etc/kcpassword \
  --file /tmp/loginwindow.plist:../../Library/Preferences/com.apple.loginwindow.plist \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

On the first boot, `loginwindow` may import the `Dock`, `Finder` and `SystemUIServer` agents without spawning them. Stage the measured kickstart workaround and Setup Assistant completion:

```bash
KICK='for i in $(seq 1 120); do launchctl print gui/501 >/dev/null 2>&1 && break; sleep 1; done; sleep 10; launchctl kickstart -k gui/501/com.apple.Dock.agent; launchctl kickstart -k gui/501/com.apple.Finder; launchctl kickstart -k gui/501/com.apple.SystemUIServer.agent'

sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --setup-done \
  --run 0 "$KICK" \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

After all staging passes, write `data-store.img` back to the APFS partition again (same `dd` command as above), then boot the safe entry. Once the desktop is reachable, install `x1e-absentd`, disable `com.apple.talagent`, and apply the remaining post-install steps from [step 8](install.md#8-after-you-reach-the-desktop).

The native `NativeAdrenoMetalV2.bundle` can be built by the GitHub Actions workflow [`.github/workflows/native-metal.yml`](../../.github/workflows/native-metal.yml) without a local Mac. Trigger it with **Actions → Native Metal bundle → Run workflow**, download the `NativeAdrenoMetalV2-bundle` artifact (it contains `NativeAdrenoMetalV2.bundle`), and install it on the Yoga.
