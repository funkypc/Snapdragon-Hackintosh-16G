# 不需要 Apple Silicon Mac 的安裝流程

[简体中文](../zh-CN/mac-free.md) · **繁體中文** · [English](../en/mac-free.md)

此分支的目標是讓 Snapdragon Hackintosh 的安裝流程不再依賴 Apple Silicon Mac。27.3（26C60）系統碟在 Yoga 的 Linux 上以 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 製作，核心與 trustcache 也在 Linux 上建置，原生 Adreno Metal 套件可由 GitHub Actions 建置。其餘 macOS 側步驟在已開機的 Yoga 本機完成。

此流程已於 Yoga Slim 7x（83ED）、Ubuntu 26.04 與 macOS 27.3（26C60）實測，不需要額外的 Mac。

## 與標準安裝教學的差異

- 標準教學[第 4.2 節](install.md)的系統碟步驟改為 DroidVM 在 Linux 上的 `product.py disk` 流程。4.3 節與第 6–7 節不變。
- DroidVM 把 **xART** 卷宗放在與 System、Data 相同的 APFS 容器內。核心只有在所在分割區帶有 iSC 分割區類型時才會找到它，因此寫入 DroidVM 容器後，APFS 分割區應使用 GPT 類型 `69646961-6700-11AA-AA11-00306543ECAC`（`Apple APFS Pre-Boot`）。iSC 分割區仍依第 3 節建立，但會被清零；只使用其最後 1 MiB 作為核心日誌環。
- trustcache 仍使用**同一份 27.3 26C60 IPSW** 建置。`tools/stage1-kc/build-kc-x1e.sh` 全程在 Linux 上執行。
- 原生 Metal 套件可由 GitHub Actions 工作流程 [`.github/workflows/native-metal.yml`](../../.github/workflows/native-metal.yml) 建置並下載 artifact，不需要本機 Mac；工作流程使用設定好的 `xcode-27` macOS runner。
- 第 8 節中只能在 macOS 執行的輔助建置（音訊 HAL、視訊守護程序、`x1e-dp0d`、藍牙工具）可在**已開機的 Yoga 的 macOS** 上執行，不需要第二台 Mac。

## 事前準備

- aarch64 Linux（實測 Ubuntu 26.04），安裝 `python3`、`git`、`make`、`clang` 以及 DroidVM 需要的相依套件。
- DroidVM 的 `artifacts/` 所在檔案系統至少剩餘 **60 GiB**（輸入下載約 14 GiB；48 GiB 稀疏容器實際佔用約 21 GiB 磁碟）。
- 在 `~/Documents/Github/xnulinux-dvm` 放置一份 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 檢出（或使用 `--droidvm PATH`）。
- 一份 `UniversalMac_27.3_26C60_Restore.ipsw` 用於 trustcache 步驟（`25,970,289,534` 位元組）。

需要可用的非特權 user namespace。磁碟建置以一般使用者執行，**不要**用 `sudo`；DroidVM 會在內部提示輸入 sudo 密碼：

```bash
unshare -r id -u   # 必須輸出 0
```

如果失敗，可為本次建置放開非特權 user namespace（重新開機後失效）：

```bash
sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0
unshare -r id -u
```

## 1. 在 Linux 上建置 APFS 容器

在儲存庫根目錄執行：

```bash
tools/mac-free/make-system-disk.sh --jobs "$(nproc)"
```

指令碼會把 `tools/mac-free/configs/` 中固定的兩份 26C60 設定複製到 DroidVM 檢出，並執行：

```bash
python3 scripts/macos-inputs.py --profile configs/macos-27.3-26C60.json --output artifacts/27.3/inventory
python3 scripts/setup-env.py sources --part install --jobs <N>
python3 scripts/product.py --product 26c60 inputs
python3 scripts/product.py --product 26c60 disk artifacts/27.3/disk
```

如果 `artifacts/27.3/disk` 已存在，指令碼會安全停止；需要取代時加 `--clean` 重跑。

此設定的實測輸出：

| 欄位 | 值 |
| --- | ---: |
| `bytes` | `51539607552`（48 GiB） |
| `window_offset` | `1581056` |
| `data-store.img` 實際佔用 | 約 21 GiB（稀疏檔案，表觀 49 GiB） |
| `disk.json` | System/Data/卷組 UUID |

請一律以 `artifacts/27.3/disk/disk.json` 中的實際值為準；指令碼也會印出這些值。

## 2. 寫入 APFS 容器並清零 iSC 分割區

先確認分割區編號。下列範例中 `p6` = macOS/APFS，`p7` = 501 MiB iSC：

```bash
lsblk -o NAME,SIZE,PARTTYPENAME,PARTLABEL /dev/nvme0n1
sudo sgdisk --backup="/root/gpt-before-mac-free-$(date +%Y%m%d-%H%M%S).bin" /dev/nvme0n1
```

在 `~/Documents/Github/xnulinux-dvm/artifacts/27.3/disk` 中執行：

```bash
sudo dd if=data-store.img of=/dev/nvme0n1p6 bs=8M iflag=skip_bytes,count_bytes \
  skip=1581056 count=51539607552 conv=fsync status=progress
sync
sudo blockdev --flushbufs /dev/nvme0n1p6

sudo dd if=/dev/zero of=/dev/nvme0n1p7 bs=1M \
  count=$(( $(sudo blockdev --getsize64 /dev/nvme0n1p7) / 1048576 )) conv=fsync status=progress
sync
```

接著把 **APFS** 分割區的 GPT 類型改成單容器配置所需的 iSC 提示類型：

```bash
sudo sgdisk --typecode=6:69646961-6700-11AA-AA11-00306543ECAC /dev/nvme0n1
sudo partprobe /dev/nvme0n1
```

這與標準教學第 3 節不同（那裡 p6 維持一般 Apple APFS 類型）。修改前先備份 GPT；如需還原，可把類型改回 `7C3457EF-0000-11AA-AA11-00306543ECAC`。

## 3. 填寫本機設定並繼續

```bash
cd ~/Snapdragon-Hackintosh
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
```

在 `config/machine.env` 中設定：

- `X1E_ROOT_UUID` = `disk.json` 中的 `system.uuid`
- `X1E_BOOT_UUID` = `disk.json` 中的 `data.uuid`（Data 卷組 UUID）

之後繼續標準教學的[第 6 節](install.md)與[第 7 節](install.md)：用同一份 26C60 IPSW 建置 trustcache，建置核心集合，部署到 ESP，並先啟動 `macos-safe` 條目。

## 4. 首次開機與 Data 預置

全新的 DroidVM 容器沒有本機使用者、自動登入或 Setup Assistant 完成狀態。實測流程是在寫入映像前，用 DroidVM 的 `stage-gpu-plugin.py` 和 xnulinux 的 `gui-user.py` 把這些內容預置進 `data-store.img`。首次桌面工作階段需要 CPU Metal 套件：

```bash
mkdir -p ~/x1e-gpu && cd ~/x1e-gpu
curl -fLO https://github.com/AFK-surf/xnulinux/releases/download/v2026.12.7/SHA256SUMS
curl -fLO https://github.com/AFK-surf/xnulinux/releases/download/v2026.12.7/XnuCpuMetal.bundle.tar.gz
sha256sum -c SHA256SUMS --ignore-missing
tar xzf XnuCpuMetal.bundle.tar.gz
```

建立使用者帳號與開機 home 作業（範例憑證為 `user`/`user`，請在下列命令中統一套用）：

```bash
cd ~/Documents/Github/xnulinux-dvm
sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --user user:user \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

DroidVM 的 `--user` 只建立帳號，不會寫入讓 `loginwindow` 略過 MiniBuddy 所需的使用者層級檔案。下面從 System 卷宗的 User Template 補齊：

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

建立自動登入檔案並寫入 Data：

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

首次開機時，`loginwindow` 可能只匯入 `Dock`、`Finder` 和 `SystemUIServer` 的 agent 而不啟動它們。預置實測過的 kickstart 規避方案與 Setup Assistant 完成狀態：

```bash
KICK='for i in $(seq 1 120); do launchctl print gui/501 >/dev/null 2>&1 && break; sleep 1; done; sleep 10; launchctl kickstart -k gui/501/com.apple.Dock.agent; launchctl kickstart -k gui/501/com.apple.Finder; launchctl kickstart -k gui/501/com.apple.SystemUIServer.agent'

sudo MACOS_TAG=27.3 python3 scripts/stage-gpu-plugin.py \
  --base artifacts/27.3/disk/scratch-data.img \
  --disk artifacts/27.3/disk/data-store.img \
  --setup-done \
  --run 0 "$KICK" \
  ~/x1e-gpu/XnuCpuMetal.bundle
```

所有預置完成後，再把 `data-store.img` 寫回 APFS 分割區（同上文的 `dd` 指令），然後啟動 safe 條目。能進入桌面後，再安裝 `x1e-absentd`、停用 `com.apple.talagent`，並完成[第 8 節](install.md)的其餘安裝後步驟。

原生 `NativeAdrenoMetalV2.bundle` 可由 GitHub Actions 工作流程 [`.github/workflows/native-metal.yml`](../../.github/workflows/native-metal.yml) 建置，無需本機 Mac：在 **Actions → Native Metal bundle → Run workflow** 觸發，下載 `NativeAdrenoMetalV2-bundle` artifact（內含 `NativeAdrenoMetalV2.bundle`），再在 Yoga 上安裝。
