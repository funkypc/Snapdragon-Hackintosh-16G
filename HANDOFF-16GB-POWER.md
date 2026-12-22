# 16 GB Power Integration — Linux Handoff

**Branch:** `16gb-ram-power-integration` (local on the Mac checkout until pushed to `origin`).
**Target hardware:** Lenovo Yoga Slim 7x 83ED, Snapdragon X1E-78-100, **16 GB RAM**, 12 CPUs.
**Current macOS on the laptop:** 27.3 (`26C60`), `hw.model=Mac17,11`. The macOS APFS partition already contains the user's account, apps, settings and data.

> **STOP — preserve the existing macOS data.** This branch does **not** require rebuilding the macOS image or touching APFS.
> Never run `mk-macvm-disk.sh`, `tart`, `sgdisk -n`, `mkfs`, `dd if=mac.img of=/dev/nvme0n1p...`, `losetup` writes, or any restore-from-fresh-image step against this laptop.
> Do **not** erase, resize, reformat, or recreate the APFS partition, the iSC partition, the GPT, any firmware partition, or any Windows/Linux partition.
> Do **not** change `BootOrder`; use one-shot `BootNext`.

## 1. What is on this branch

Merged/ported so far:

| Commit | What it does |
| --- | --- |
| `1d5e85e` | Baseline power tuning: `x1e-gpu-cboost=0`, `x1e-input-boost=0`, `x1e-ddr-bw-floor=0`, `x1e-gpu-slumber=1`, `x1e-gpu-dcvs-min=1`, `x1e-gpu-dcvs-swap-opp=0`, `x1e-gpu-anim-opp=0`; default TSENS limit lowered **95 → 80 C** in `X1EGopDisplay.cpp` |
| `662a2f1` | Merge of `origin/16gb-ram-support` (`213e046`): absentd deployment notes and `mac-amfi-launch-permissive=1` boot arg |
| `45b0a27` | Merge of `upstream/main` (`249e467`): GPU/Metal, FastRPC, USB, NPU, boot-arg length checker and macOS absentd build support |
| `b3f7c0f` | Cockyleon `e61e2b9`: Yoga EC/GENI I2C5 fan register fix + `I2C_STOP_ON_BUS` bus self-heal |
| `4bde86c` | Cockyleon `1579127`: Linux schedutil CPU governor (`gov=4`) + stationary-cursor wake filter |
| `c77e4df` | Cockyleon `c2f02f6`: GPU DCVS light-load downclock / input & animation floor fix (unlocks idle 1250 MHz pin) |
| `65838f0` | Cockyleon `4653942` **selectively**: schedutil fast-ramp/6 ms tick/multi-cluster HID assist and split DDR bandwidth floor. Battery charge-limit and GPIO71 lid hunks were intentionally dropped because upstream already has newer battery/SMC code |
| `9be232f` | Cockyleon `f8bad14`: `GpuPtArena` O(1) hash, 4-tier smooth GPU DCVS ladder, light-load ACV unlock, secondary-cluster schedutil tuning |
| `78f97a6` | Selective port of `6b61047`: GPU slumber timing switched from `CNTVCT_EL0` to `nowUs()`/`mach_absolute_time` to avoid timer overflow. Cross-ring sync hunks were dropped (upstream has its own cross-ring path) |
| `e35c723` | Final 16 GB boot-entry defaults: schedutil (`x1e-cpufreq=4`), `x1e-gpu-preempt=1`, GPU DCVS target 65 / swap 3 / anim 3 / cboost 0, split DDR floor, input boost off, **GPU runtime slumber held off** |

Current boot-argument intent in `config/unixnu.toml`:

- `x1e-cpufreq=4` — schedutil. Do not pass `x1e-cpufreq=3`.
- `x1e-input-boost=0`, `x1e-gpu-cboost=0` — no UI boost floors.
- `x1e-gpu-dcvs-swap-opp=3`, `x1e-gpu-anim-opp=3`, `x1e-ddr-bw-floor=1` — cockyleon balanced DCVS defaults.
- `x1e-gpu-slumber=0` — **deliberately off for now.** Cockyleon's slumber stability set (`59fb773` + `c8a446a`) depends on newer GMU power-up signatures and swap-latch work not yet ported. Do not enable `x1e-gpu-slumber=1` until that set is ported and smoke-tested.
- `mac-amfi-launch-permissive=1` — keep the fork's working value; do not revert to `amfi_get_out_of_my_way=1`.
- `smp=1 sheng-smp=1` and the 16 GB DRAM env below — keep.

Boot args are validated at **1017 / 1023 bytes** on `macos-dp`. Check with:

```bash
python3 tools/check-bootargs-len.py config/unixnu.toml
```

### Not yet ported (Phase 2 / later)

- Cockyleon `59fb773` + `c8a446a`: GPU Slumber stability (PREPARE_SLUMBER/OOB/CM3 power order, warm power-up retries, fine-grained failure counters, swap-latch diagnostics). Port only as a dependency-complete set; then retest `x1e-gpu-slumber=1`.
- Cockyleon deep-sleep set (`c534c38`, `90d8045`, `efed29c`, `b28714a`, `969a42f`, final `f4fb74f`/`dea3681` equivalent) including `x1e-sleep=1`, CPUIdle/OSI, and sub-watt sleep. Do not add `x1e-sleep=1` until the full set is merged and verified on 16 GB.
- Dynamic-wallpaper VPU33 bypass (`092ef8e`, `7363ba0`, `33db468`), only relevant if `x1e-vt-encoderd`/VPU33 is deployed.
- Real `dasd` migration (`98999fd`): currently the branch keeps `k27-deny-exec=/usr/libexec/dasd` and the already-installed `/usr/local/libexec/x1e-absentd` stand-in. Do not change this during the kernel update.

`cockyleon/dev` is a useful reference, not a drop-in merge: it is based on old upstream `b7eb8dd`, is 190 commits ahead / 54 behind `upstream/main`, and contains triple-boot, camera, BT, NPU, Wi-Fi and partition-specific work. Cherry-pick or port individual commits; do not merge the whole branch into this one.

## 2. 16 GB DRAM configuration (must be correct before building)

The ADT builder defaults to the **32 GB** memory map. On this laptop, `config/machine.env` (git-ignored, machine-local) must contain:

```bash
X1E_DRAM_BASE=0x880000000
X1E_DRAM_SIZE=0x380000000
```

This is the measured 16 GB 83ED layout: 14 GiB span above `dram-base`, DRAM top `0xC00000000`; `hw.memsize` derives 16 GiB.

Before building, verify without printing the whole machine.env (it contains serials/UUIDs):

```bash
grep -E '^X1E_DRAM_(BASE|SIZE)=' config/machine.env
# expect exactly:
# X1E_DRAM_BASE=0x880000000
# X1E_DRAM_SIZE=0x380000000
```

If `machine.env` is absent, copy `config/machine.env.example` and ask the user for the machine-local identity/disk values — **never commit `config/machine.env`**. Never regenerate identity or disk-layout values that are already present; just preserve the file.

## 3. Build on Linux

Run from the Linux checkout of this branch:

```bash
cd ~/Snapdragon-Hackintosh
git status --short --branch
# Expect branch 16gb-ram-power-integration, clean tree.
grep -E '^X1E_DRAM_(BASE|SIZE)=' config/machine.env

tools/fetch-refs.sh
tools/build-unixnu-efi.sh
tools/stage1-kernel/prepare-tree.sh
tools/stage1-kc/build-kc-x1e.sh
python3 tools/check-bootargs-len.py config/unixnu.toml
```

Profile note: build the **same KC profile currently installed on the laptop**. If the image uses the `26C60` profile, follow `docs/en/install.md` §6.1 (`X1E_KC_PROFILE=26C60`, `X1E_MACOS_BUILD=custom`, matching trustcache) and deploy with `--kc-profile 26C60`. If it uses the default `legacy` profile, use the commands above unchanged. Do not mix trust caches from different macOS builds.

`build-kc-x1e.sh` compiles XNU, the native GPU/display/EC kexts and `tools/stage4-absentd` dependencies from the branch; it does not write to APFS.

## 4. Deploy safely to the ESP (Linux)

```bash
sudo tools/backup-boot.sh
sudo tools/deploy-esp.sh                 # add --kc-profile 26C60 if that is the installed profile
# or, if the ESP is not auto-detected:
# sudo tools/deploy-esp.sh --esp /boot
```

`deploy-esp.sh` is the only intended disk write on the laptop. It:

- writes only `<ESP>/EFI/UniXNU/` (`UniXNU.efi`, `Drivers/DarwinBoot.efi`, `Payloads/kc-x1e.macho*`, `unixnu.toml`);
- backs up the previous `EFI/UniXNU/` into `build/esp-backup/UniXNU-<timestamp>/`;
- verifies SHA-256 after copying;
- creates/uses the "UniXNU (macOS)" entry with `--create-only` and sets only one-shot `BootNext`, leaving `BootOrder` unchanged.

Keep the `backup-boot.sh` folder and `build/esp-backup/` copy off-machine. Before rebooting, confirm `lsblk` and the boot entry show the same disk; if the ESP mountpoint is ambiguous, pass the correct `--esp` explicitly.

**Do not** run install guide steps 3, 4.2, `mk-macvm-disk.sh`, `tart`, APFS growth, or image-writing steps on this laptop. The existing Data volume already holds user data and the installed `/usr/local/libexec/x1e-absentd`.

## 5. Verify after booting macOS

Boot the one-shot UniXNU entry. Then run on the laptop:

```bash
sw_vers
sysctl -n hw.memsize
sysctl -n debug.x1e_cpufreq_gov debug.x1e_cpufreq_clusters
sysctl -n debug.x1e_gpu_dcvs_target debug.x1e_gpu_dcvs_swap_opp debug.x1e_gpu_anim_opp \
  debug.x1e_gpu_compute_boost debug.x1e_ddr_bw_floor debug.x1e_gpu_slumber debug.x1e_gpu_slumber_stats
sysctl -n debug.x1e_thermal_limit_c debug.x1e_tsens debug.x1e_ec_fan
```

Expected:

- `hw.memsize` = `17179869184` (16 GiB).
- `debug.x1e_cpufreq_gov` = `4`; idle clocks should settle near 710 MHz (`debug.x1e_cpufreq_clusters` shows `c0=710400kHz(...)`), not 3.4 GHz.
- `debug.x1e_gpu_dcvs_target=65`, swap `3`, anim `3`, compute boost `0`, DDR floor `1`, **slumber `0`** on this phase.
- `debug.x1e_thermal_limit_c=80`; CPU c0 should stay roughly ≤80 C under normal desktop load, with GPU cool/quiet downclocking (a 69–80 C range was measured on this 16 GB laptop with the runtime tuning).
- `x1e-absentd` still runs as `/usr/libexec/dasd`; do not re-enable `com.apple.talagent`.

## 6. Failure recovery

- If macOS does not boot or hangs: power off, boot Linux (one-shot `BootNext` or normal `BootOrder` returns to Linux/Windows). Restore the previous `EFI/UniXNU/` from `build/esp-backup/UniXNU-<timestamp>/` or the `backup-boot.sh` archive; do not touch APFS. Re-deploy only after fixing the build.
- If boot hangs before userspace, the previous kernel collection and `unixnu.toml` from `build/esp-backup` are the rollback payload.
- The macOS partition is user data; never "fix" a boot issue by reinstalling the image over it.

## 7. Handy local checks from the Mac (for reference)

The power branch has been built and deployed from Ubuntu; live telemetry confirms `hw.memsize=16 GiB`, `x1e-cpufreq=4`, thermal limit 80, GPU DCVS 65/3/3, and slumber 0. The next kernel build must include the reboot fix in section 8.

## 8. Known macOS 27.3 blockers found on this laptop (2026-12-22)

### 8.1 Apple-menu Restart freezes — stackshot panic during shutdown

The freeze happens after `WindowServer` exits, while launchd is in shutdown and takes a stall-report stackshot. The iSC ring captured:

```text
panic(cpu 4 caller ...): delta thread snapshot count mismatch while capturing snapshots for task ... expected 111, found 110 @kern_stackshot.c:5185
```

`kern_stackshot.c` counts delta threads, allocates arrays, then walks the task's thread list again. Threads can exit between the two passes, so the count changes; the `#if DEBUG || DEVELOPMENT` consistency check panics instead of finishing the stackshot. `0045-x1e-stackshot-tolerate-thread-churn.patch` zero-fills the reserved arrays, bounds every fill, and logs instead of panicking. It is added to `patches/xnu-x1e/series` after `0044`; rebuild and deploy the KC, then test Apple-menu Restart. The earlier `0020`/`0028`/`0029` reboot patches remain in place.

### 8.2 exFAT via FSKit is effectively read-only and can wedge DiskArbitration

macOS 27.3 mounts exFAT through FSKit (`fskitd`/`UVFSService`/`com.apple.fskit.exfat`). On this laptop, both the internal `Shared` partition (`disk0s8`) and an exFAT USB flash drive fail writes:

- `IOStorageFamily disk0s8: device is not writeable.`
- `lifs methodWriteMeta: write_meta failed with err 30` (`EROFS`)
- `UVFSService EXFAT_EndBlockmap: offset + length > file's allocated size`
- `fskitd lifs_endio_send_block_invoke: Got error 22`

`fsck_exfat -n` reports the volume OK; raw writes to an unmounted non-exFAT partition on the same disk succeed, so this is an FSKit/exFAT issue, not corruption or hardware. Writes are cached in memory only and disappear on reboot. `diskutil unmount` can then hang in `U`, and `ls /Volumes` / `diskutil info` block until reboot.

Workarounds: do not use exFAT volumes for macOS writes or cross-OS handoff on this image; use APFS for macOS data and a network share or Linux/Windows for exFAT access. If DiskArbitration/FSKit wedges, `launchctl kickstart -k system/com.apple.filesystems.fskitd` can restore USB probing, but does not fix writes. Do not use `Shared` or an exFAT flash drive to carry the Linux reboot log; paste the output or use a non-exFAT share.

### 8.3 Battery dim-before-sleep leaves black screen with cursor (`Display request 2 failed ... 1004`)

On battery, macOS had `lessbright=1` (dim display before sleep). At `11:41:28` the panel dimmed to ~1% and at `11:41:30` a wake request arrived during that dim transition:

```text
WindowServer: [ Display:Power ] Broadcast: Will Wake
powerd: Display request 2 failed with error code 1004 description: (null)   # kCGErrorCannotComplete
```

WindowServer still broadcast `Did Wake`, but brightness stayed at ~1% until the next full display-off/on, so the panel looked black with only the cursor visible. `XnuDisplay::do_power_state_change_gated()` was not called during that failed wake; full display off/on at `11:43:43 -> 11:44:21` succeeded.

Applied workaround on the laptop (already configured):

```bash
sudo pmset -b lessbright 0      # skip dim-before-sleep on battery
sudo pmset -b displaysleep 30   # or 0
sysadminctl -screenLock off -password -
```

With `lessbright=0`, idle sleep goes directly to full display off/on, which works. A real fix would require porting the newer display power sequence (DPU pause/resume + eDP panel power) from `cockyleon/dev` and retesting; the `1004` failure itself is in WindowServer's dim-to-on control path.

### 8.4 Open issue: cursor freeze/pinwheel during app switching

Observed on 2026-12-22 ~12:40–12:42: cursor froze with a spinning wait cursor while Cmd-Tabbing between Kilo and Terminal. Evidence:

- `WindowServer` repeatedly logs `[com.apple.coreanimation:Cursor] Cursor disabled: failed set_cursor_surface` (12:40:54, 12:41:12, 12:41:19, 12:41:26, 12:41:37, 12:41:43, 12:42:24).
- `X1EGpuDcvsBusyPct=99` while thermal throttling briefly pinned the GPU to OPP 2 (390 MHz); CPU c0 also hit 94.8 C (`thr=2`) during the same period.
- Afterward `ps`/`pgrep`/full process enumeration hung, while individual `ps -p` worked; `ps -p 157` (loginwindow) itself hangs, and `WindowServer` showed state `Us`. This is the same class of `proc_iterate` transition stall as the earlier process-enumeration bug, now with `loginwindow`/`WindowServer` involved.
- `failed set_cursor_surface` is also reported on stock macOS 26/27 under WindowServer load or malformed Electron/menu-bar window-constraint traffic; no `_CGXPackagesSetWindowConstraints: Invalid window` spam was seen here. Kilo is an Electron app and was the focused app during the failures, so an app-triggered WindowServer/cursor-surface bug is plausible, but not proven.

No fix applied yet. Next diagnostic step: capture `sample`/spindump of `WindowServer` and `loginwindow` with sudo while the freeze is active, and correlate with GPU OPP/thermal state and the focused app.
