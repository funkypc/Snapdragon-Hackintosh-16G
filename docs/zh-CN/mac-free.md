# 不需要 Apple Silicon Mac 的安装流程

**简体中文** · [繁體中文](../zh-TW/mac-free.md) · [English](../en/mac-free.md)

本分支的目标是让 Snapdragon Hackintosh 的安装流程不再依赖 Apple Silicon Mac。27.3（26C60）系统盘在 Yoga 的 Linux 上用 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 制作，内核和 trustcache 也在 Linux 上构建，原生 Adreno Metal 包可由 GitHub Actions 构建。其余 macOS 侧步骤在已经启动的 Yoga 本机上完成。

本流程已在 Yoga Slim 7x（83ED）、Ubuntu 26.04 和 macOS 27.3（26C60）上实测，不需要额外的 Mac。

## 与标准安装教程的区别

- 标准教程[第 4.2 节](install.md)的系统盘步骤替换为 DroidVM 在 Linux 上的 `product.py disk` 流程。4.3 节和第 6–7 节不变。
- DroidVM 把 **xART** 卷放在与 System、Data 相同的 APFS 容器里。内核只有在所在分区带有 iSC 分区类型时才会找到它，因此写入 DroidVM 容器后，APFS 分区应使用 GPT 类型 `69646961-6700-11AA-AA11-00306543ECAC`（`Apple APFS Pre-Boot`）。iSC 分区仍按第 3 节创建，但会被清零；只使用其最后 1 MiB 作为内核日志环。
- trustcache 仍使用**同一份 27.3 26C60 IPSW** 构建。`tools/stage1-kc/build-kc-x1e.sh` 全程在 Linux 上运行。
- 原生 Metal 包可由 GitHub Actions 工作流 [`.github/workflows/native-metal.yml`](../../.github/workflows/native-metal.yml) 构建并下载 artifact，不需要本机 Mac；工作流使用配置好的 `xcode-27` macOS runner。
- 第 8 节中仅能在 macOS 上执行的辅助构建（音频 HAL、视频守护进程、`x1e-dp0d`、蓝牙工具）可以在**已启动的 Yoga 的 macOS** 上运行，无需第二台 Mac。

## 前置条件

- aarch64 Linux（实测 Ubuntu 26.04），安装 `python3`、`git`、`make`、`clang` 以及 DroidVM 要求的依赖。
- DroidVM 的 `artifacts/` 所在文件系统至少剩余 **60 GiB**（输入下载约 14 GiB；48 GiB 的稀疏容器实际占用约 21 GiB 磁盘）。
- 在 `~/Documents/Github/xnulinux-dvm` 放一份 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 检出（或使用 `--droidvm PATH`）。
- 一份 `UniversalMac_27.3_26C60_Restore.ipsw` 用于 trustcache 步骤（`25,970,289,534` 字节）。

需要可用的非特权 user namespace。磁盘构建以普通用户运行，**不要**用 `sudo`；DroidVM 会在内部提示输入 sudo 密码：

```bash
unshare -r id -u   # 必须输出 0
```

如果失败，可为本次构建放开非特权 user namespace（重启后失效）：

```bash
sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0
unshare -r id -u
```

## 1. 在 Linux 上构建 APFS 容器

在仓库根目录运行：

```bash
tools/mac-free/make-system-disk.sh --jobs "$(nproc)"
```

脚本会把 `tools/mac-free/configs/` 中固定的两份 26C60 配置复制进 DroidVM 检出，并运行：

```bash
python3 scripts/macos-inputs.py --profile configs/macos-27.3-26C60.json --output artifacts/27.3/inventory
python3 scripts/setup-env.py sources --part install --jobs <N>
python3 scripts/product.py --product 26c60 inputs
python3 scripts/product.py --product 26c60 disk artifacts/27.3/disk
```

如果 `artifacts/27.3/disk` 已存在，脚本会安全停止；需要替换时加 `--clean` 重跑。

该配置的实测输出：

| 字段 | 值 |
| --- | ---: |
| `bytes` | `51539607552`（48 GiB） |
| `window_offset` | `1581056` |
| `data-store.img` 实际占用 | 约 21 GiB（稀疏文件，表观 49 GiB） |
| `disk.json` | System/Data/卷组 UUID |

请始终以 `artifacts/27.3/disk/disk.json` 中的实际值为准；脚本也会打印这些值。

## 2. 写入 APFS 容器并清零 iSC 分区

先确认分区编号。下面示例中 `p6` = macOS/APFS，`p7` = 501 MiB iSC：

```bash
lsblk -o NAME,SIZE,PARTTYPENAME,PARTLABEL /dev/nvme0n1
sudo sgdisk --backup="/root/gpt-before-mac-free-$(date +%Y%m%d-%H%M%S).bin" /dev/nvme0n1
```

在 `~/Documents/Github/xnulinux-dvm/artifacts/27.3/disk` 中执行：

```bash
sudo dd if=data-store.img of=/dev/nvme0n1p6 bs=8M iflag=skip_bytes,count_bytes \
  skip=1581056 count=51539607552 conv=fsync status=progress
sync
sudo blockdev --flushbufs /dev/nvme0n1p6

sudo dd if=/dev/zero of=/dev/nvme0n1p7 bs=1M \
  count=$(( $(sudo blockdev --getsize64 /dev/nvme0n1p7) / 1048576 )) conv=fsync status=progress
sync
```

然后把 **APFS** 分区的 GPT 类型改成单容器布局所需的 iSC 提示类型：

```bash
sudo sgdisk --typecode=6:69646961-6700-11AA-AA11-00306543ECAC /dev/nvme0n1
sudo partprobe /dev/nvme0n1
```

这与标准教程第 3 节不同（那里 p6 保持普通 Apple APFS 类型）。修改前先备份 GPT；如需回滚，可把类型改回 `7C3457EF-0000-11AA-AA11-00306543ECAC`。

## 3. 填写机器配置并继续

```bash
cd ~/Snapdragon-Hackintosh
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
```

在 `config/machine.env` 中设置：

- `X1E_ROOT_UUID` = `disk.json` 中的 `system.uuid`
- `X1E_BOOT_UUID` = `disk.json` 中的 `data.uuid`（Data 卷组 UUID）

之后继续标准教程的[第 6 节](install.md)和[第 7 节](install.md)：用同一份 26C60 IPSW 构建 trustcache，构建内核集合，部署到 ESP，并先启动 `macos-safe` 条目。

## 4. 首次启动与 Data 预置

全新的 DroidVM 容器没有本地用户、自动登录或 Setup Assistant 完成状态。实测流程是在写入镜像前，用 DroidVM 的 `stage-gpu-plugin.py` 和 xnulinux 的 `gui-user.py` 把这些内容预置进 `data-store.img`。首次桌面会话需要 CPU Metal 包：

```bash
mkdir -p ~/x1e-gpu && cd ~/x1e-gpu
curl -fLO https://github.com/AFK-surf/xnulinux/releases/download/v2026.12.7/SHA256SUMS
curl -fLO https://github.com/AFK-surf/xnulinux/releases/download/v2026.12.7/XnuCpuMetal.bundle.tar.gz
sha256sum -c SHA256SUMS --ignore-missing
tar xzf XnuCpuMetal.bundle.tar.gz
```

创建用户账户和开机 home 作业（示例凭据为 `user`/`user`，请在以下命令中统一替换）：

```bash
cd ~/Documents/Github/xnulinux-dvm
sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --user user:user \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

DroidVM 的 `--user` 只创建账户，不会写入让 `loginwindow` 跳过 MiniBuddy 所需的用户级文件。下面从 System 卷的 User Template 补齐：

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

创建自动登录文件并写入 Data：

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

首次启动时，`loginwindow` 可能只导入 `Dock`、`Finder` 和 `SystemUIServer` 的 agent 而不启动它们。预置实测过的 kickstart 规避方案和 Setup Assistant 完成状态：

```bash
KICK='for i in $(seq 1 120); do launchctl print gui/501 >/dev/null 2>&1 && break; sleep 1; done; sleep 10; launchctl kickstart -k gui/501/com.apple.Dock.agent; launchctl kickstart -k gui/501/com.apple.Finder; launchctl kickstart -k gui/501/com.apple.SystemUIServer.agent'

sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --setup-done \
  --run 0 "$KICK" \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

所有预置完成后，再把 `data-store.img` 写回 APFS 分区（同上文的 `dd` 命令），然后启动 safe 条目。能进入桌面后，再安装 `x1e-absentd`、禁用 `com.apple.talagent`，并完成[第 8 节](install.md)的其余安装后步骤。

原生 `NativeAdrenoMetalV2.bundle` 可由 GitHub Actions 工作流 [`.github/workflows/native-metal.yml`](../../.github/workflows/native-metal.yml) 构建，无需本机 Mac：在 **Actions → Native Metal bundle → Run workflow** 触发，下载 `NativeAdrenoMetalV2-bundle` artifact（其中包含 `NativeAdrenoMetalV2.bundle`），再在 Yoga 上安装。
