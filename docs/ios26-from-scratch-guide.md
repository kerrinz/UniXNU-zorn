# Redmi K80 (`zorn`) `iOS 26.6.2 (23G90)` End-to-End From-Scratch Build & Boot Guide

[Back to README](../README.md) · [返回中文 README](../README_CN.md)

This guide walks an external **Redmi K80 (`zorn`, SM8650-AB, 12 GB / 16 GB RAM, 256 GB / 512 GB / 1 TB UFS)** owner through building every single component — UEFI bootloader (`UniXNU.efi`, `DarwinBoot26.efi`, 3 MiB `SILICIUM_UEFI.fd`), 32 GiB HFSX root + freestanding persistent-Data PID 1 + 33-block `SHNGDATA` header, per-device GPT geometry headers, Mesa IR3 + Route 3 NativeMetal, all 1,595 kernel objects, and final Android v4 `boot.img` — starting **only** from:

1. `UniXNU-zorn` (this repository, `--recursive`)
2. `uefi-zorn`
3. Official `UniXNU`
4. Your own bootloader-unlocked Redmi K80 (`zorn`, slot `_a`, with Recovery + `adb`/`fastboot`)
5. Official Apple **`iPhone18,1_26.6.2_23G90_Restore.ipsw`** (`iOS 26.6.2`, build `23G90`)

No sibling device repositories (`UniXNU-houji`, etc.), no prebuilt `.o` caches, and no redistributed proprietary firmware or Apple binaries are required.

---

## Step 0: Host Prerequisites (macOS)

Install Xcode (with the iPhoneOS SDK) and Homebrew dependencies:

```sh
brew install llvm lld bison meson ninja dtc mtools openssl android-platform-tools
# Optional (recommended for automatic AEA FCS key decryption of the IPSW):
brew install blacktop/tap/ipsw
# Rust nightly (needed by Route 3 NativeMetal):
rustup toolchain install nightly
rustup component add rust-src --toolchain nightly
```

Clone the three repositories into one parent workspace directory (`$WORK`):

```sh
mkdir -p "$WORK" && cd "$WORK"
git clone https://github.com/UniXNU/UniXNU.git
git -C UniXNU checkout 39364ec9148c9d761b64ca0d9921b1d45ea25c18
git -C UniXNU submodule update --init drivers/RamBlock drivers/QcomBaseband kits/ArmSmmu4K kits/XnuPrelink
git clone --recursive https://github.com/kerrinz/UniXNU-zorn.git
git clone https://github.com/kerrinz/uefi-zorn.git
```

Verify all host tools and run repository preflight checks:

```sh
python3 -B UniXNU-zorn/scripts/prepare-zorn-ios26-install.py --stage check-tools
bash UniXNU-zorn/scripts/check-zorn-host.sh
```

Ensure you have at least **60–80 GB** of free disk space for temporary IPSW volume extraction, the 32 GiB HFSX root image, and XNU/Mesa/UEFI builds.

---

## Step 1: Extract Proprietary Firmware From Your Own Redmi K80 (Read-Only)

Boot your Redmi K80 into Recovery (`adb devices` showing `recovery`) and run the strictly read-only extractor (mounts `vendor_a`/`odm_a` and `modem_a` read-only with automatic unmount cleanup; never touches `userdata`):

```sh
SERIAL="<your-k80-adb-serial>"
python3 -B UniXNU-zorn/scripts/extract-k80-firmware.py \
  --adb-serial "$SERIAL" \
  --out "$WORK/out/k80-fw"
```

This populates:
- `$WORK/out/k80-fw/gpu/{gmu_gen70900.bin,gen70900_sqe.fw,gen70900_aqe.fw,gen70900_zap.mbn}` (verified against pinned K80 firmware hashes)
- `$WORK/out/k80-fw/iris/vpu33_4v.mbn`
- `$WORK/out/k80-fw/wifi/{amss.bin,m3.bin,board-2.bin,regdb.bin}`

*(If you already dumped `vendor_a`/`odm_a`/`modem_a` offline, pass `--vendor-dir`, `--odm-dir`, `--modem-dir`, and optionally `--fetch-linux-wifi-fw` instead of `--adb-serial`.)*

---

## Step 2: Provision the Dedicated 64 GiB `unixnu` Partition on `sda`

Redmi K80 keeps Android intact and runs iOS 26 from a dedicated **64 GiB** (`16,777,216` x 4 KiB blocks, Linux filesystem type GUID `0fc63daf-8483-4772-8e79-3d69d8477de4`, attributes `0`) GPT partition named **`unixnu`** carved from the tail of `sda` after shrinking Android `userdata`.

See [Storage Layout & Safeguards](storage-unixnu64.md) before partitioning:
- Back up your personal Android data first.
- Shrink Android `userdata` by at least 64 GiB (matching `sda`'s 4 KiB logical block alignment) and create a new GPT partition named **`unixnu`** of at least **64 GiB** (`>= 16,777,216` 4 KiB LBAs) with `attributes = 0`.
- **Never** overwrite Android `userdata`, `boot`, or `init_boot` with raw iOS images.

---

## Step 3: Prepare HFSX Root, Persistent-Data PID 1, and `SHNGDATA` Header

Place your official Apple `iPhone18,1_26.6.2_23G90_Restore.ipsw` in `$WORK/iPhone18,1_26.6.2_23G90_Restore.ipsw`, then run:

```sh
INSTALL_OUT="$WORK/out/zorn-ios26-from-scratch/install"

# 3a. Extract OS, Cryptex1,SystemOS, and Cryptex1,AppOS (decrypts .dmg.aea via ipsw or --os-aea-key/--systemos-aea-key)
python3 -B UniXNU-zorn/scripts/prepare-zorn-ios26-install.py \
  --stage extract-ipsw \
  --ipsw "$WORK/iPhone18,1_26.6.2_23G90_Restore.ipsw" \
  --out "$INSTALL_OUT"

# 3b. Compile and ad-hoc sign freestanding K80 persistent-Data PID 1 (redwood/sbin/init)
python3 -B UniXNU-zorn/scripts/prepare-zorn-ios26-install.py \
  --stage build-pid1 \
  --out "$INSTALL_OUT"

# 3c. Compose the 32 GiB HFSX root image (OS + SystemOS + AppOS + PID 1 + var.skel + skip-setup)
python3 -B UniXNU-zorn/scripts/prepare-zorn-ios26-install.py \
  --stage build-root \
  --out "$INSTALL_OUT"

# 3d. Generate the 33-block (135,168 B) SHNGDATA persistent 4 GiB HFSX Data header
python3 -B UniXNU-zorn/scripts/prepare-zorn-ios26-install.py \
  --stage build-data-header \
  --out "$INSTALL_OUT"
```

---

## Step 4: Inspect Your K80's Exact Partition & Root Geometry

Read your phone's live primary and backup `sda` GPT (strictly read-only over Recovery ADB) and bind your freshly composed 32 GiB HFSX root image into `device-geometry.json`. This adapts the build automatically to **256 GB, 512 GB, or 1 TB** Redmi K80 models and your new HFSX root volume UUID:

```sh
python3 -B UniXNU-zorn/scripts/inspect-k80-device-geometry.py \
  --adb-serial "$SERIAL" \
  --root-image "$INSTALL_OUT/root/ios26-root.hfsx" \
  --out "$WORK/out/zorn-ios26-from-scratch/device-geometry.json"
```

---

## Step 5: Build the Three UEFI Bootloader Artifacts From Source

Build `UniXNU.efi` (with `ReturnPolicy.h`), `DarwinBoot26.efi` (adaptive 12 GiB PAC loader), and the 3 MiB `SILICIUM_UEFI.fd` (`ZORN_RMTFS_WINDOW=1`) directly from `UniXNU`, `uefi-zorn`, `mu_basecore`, and `Mu-Silicium`:

```sh
python3 -B UniXNU-zorn/scripts/build-zorn-ios26-uefi.py \
  --targets all \
  --unixnu "$WORK/UniXNU" \
  --uefi-zorn "$WORK/uefi-zorn" \
  --out "$WORK/out/zorn-ios26-from-scratch/uefi" \
  --jobs 4
```

*(First run clones pinned `mu_basecore` and `Mu-Silicium` if not already present locally; pass `--mu-basecore` / `--mu-silicium` to reuse existing checkouts.)*

---

## Step 6: Build the Kernel (`kernel.macho`), Route 3 NativeMetal, and `boot.img`

Run the single-entry compliant from-scratch kernel + package pipeline with your `device-geometry.json`, extracted K80 firmware, IPSW, and HFSX root image:

```sh
python3 -B UniXNU-zorn/scripts/build-zorn-ios26-kernel.py \
  --out "$WORK/out/zorn-ios26-from-scratch" \
  --unixnu "$WORK/UniXNU" \
  --ipsw "$WORK/iPhone18,1_26.6.2_23G90_Restore.ipsw" \
  --gpu-fw "$WORK/out/k80-fw/gpu" \
  --wifi-fw "$WORK/out/k80-fw/wifi" \
  --iris-fw "$WORK/out/k80-fw/iris/vpu33_4v.mbn" \
  --root-image "$INSTALL_OUT/root/ios26-root.hfsx" \
  --device-geometry "$WORK/out/zorn-ios26-from-scratch/device-geometry.json" \
  --stage all --package --jobs 4
```

What this builds automatically:
- Fetches/prepares pinned open-source upstreams (`xnu-12377.121.6`, `hfs-715`, `hakios-arm64e-dada`, `AvailabilityVersions`, `libdispatch`, `libpthread`, `IOStorageFamily`, `VerifiedRoot`, `mbedtls`, `Mesa` IR3 compiler, `NativeMetal`).
- Generates `<out>/gen-device-headers/{ZornUnixnu64.h,ZornPlatformGptPins26.h,ZornRootWindow26.h,ZornHfsImage26.h}` tailored to your exact K80 `sda` GPT and HFSX root.
- Generates `<out>/gen-fw-headers/` and `<out>/audio-hal/ZornAudioBundle26.h` at build time.
- Builds Mesa IR3 compiler for arm64e iOS 26 + Route 3 `NativeAdrenoMetal.bundle`, `wpa_supplicant`, `libzornposter26.dylib`, `ZornAudio.driver`, and all **1,595 kernel objects** (`0` undefined symbols).
- Packages `extended-trustcache.bundle`, `kernel.macho.adt` (fresh random seed), `192 MiB` `payload.img`, and the final Android v4 **`$WORK/out/zorn-ios26-from-scratch/boot/boot.img`** using the UEFI binaries from Step 5.

---

## Step 7: Install Root + `SHNGDATA` Header Into `unixnu` and Boot Safely

Generate your verified per-device installation plan and reference script:

```sh
python3 -B UniXNU-zorn/scripts/prepare-zorn-ios26-install.py \
  --stage emit-install-plan \
  --out "$INSTALL_OUT" \
  --device-geometry "$WORK/out/zorn-ios26-from-scratch/device-geometry.json" \
  --root-image "$INSTALL_OUT/root/ios26-root.hfsx" \
  --boot-img "$WORK/out/zorn-ios26-from-scratch/boot/boot.img"
```

Review `$INSTALL_OUT/install-commands.sh` carefully, then in Recovery (`zorn`, slot `_a`):

1. Confirm `/dev/block/by-name/unixnu` points to your `unixnu` partition (`first_lba`..`last_lba` matching `device-geometry.json`).
2. Write the 32 GiB HFSX root image at `unixnu` relative 4 KiB block `6291712` (`25,770,852,352` B).
3. Write the 33-block `SHNGDATA` header (`shngdata-init-33blocks.bin`) at `unixnu` relative 4 KiB block `15466496` (59 GiB).
4. Back up `/dev/block/by-name/misc` (8192 B) and verify battery temperature `<= 36.3°C`.
5. Reboot to bootloader (`adb reboot bootloader`), confirm `fastboot getvar current-slot` is `a`, and perform a **RAM-only temporary boot**:

```sh
fastboot -s "$SERIAL" boot "$WORK/out/zorn-ios26-from-scratch/boot/boot.img"
```

**Never run `fastboot flash`**. With `fastboot boot`, rebooting or watchdog expiry returns safely to Android/Recovery.

---

## Optional Customization: Watchdog Timed Reboot & Speaker/Earpiece Gain Limit

By default, this port ships with **bounded-trial safety guards** (a 300-second automatic Recovery reboot, a 180-second MPSS modem stop timer, and a hard `<= 30%` output gain ceiling on both speakers and earpiece). All of these are enforced in multiple coupled places in source code — changing only a single CLI flag or one constant will either have no effect or block GPU/audio startup.

### 1. Adjusting or Disabling the Watchdog Timed Reboot

> **Warning:** Disabling the timed Recovery reboot removes automatic unattended recovery. Keeping the hardware hang watchdog (`--pre-dxe-watchdog` + Gunyah WDT petting) enabled is strongly recommended so a hard kernel hang still reboots cleanly; if you disable all watchdogs, a kernel lockup requires holding the Power button to force reboot.

Four places control the watchdog and timed-exit lifecycle:

1. **UEFI Pre-DXE Hardware Watchdog** ([scripts/package-zorn-ios26-boot.py](../scripts/package-zorn-ios26-boot.py)):
   - Enabled by default (`--pre-dxe-watchdog`). It resets the phone only if early UEFI/kernel boot hangs before petting starts.
   - To omit it when packaging, pass `--no-pre-dxe-watchdog` (not recommended for bring-up).
2. **Kernel 300 s Timed Reboot (`zorn26_trial_seconds`)** ([native/ios26/board/ZornPlatformTrial26.c](../native/ios26/board/ZornPlatformTrial26.c)):
   - `zorn26_platform_trial_admit()` requires `zorn_wdt=1`, `zorn26_prearmed_recovery=1`, and `zorn26_trial_seconds` in `30..1200`.
   - `deadline_worker()` pets the Gunyah hardware watchdog every 10 s until `finish_counter` is reached, and then **unconditionally calls `zorn26_reset_prearmed_recovery()`** to reboot.
   - To extend the timeout, raise the upper bound in `zorn26_platform_trial_admit()` and pass `--trial-seconds <N>` to `package-zorn-ios26-boot.py` (which currently clamps `--trial-seconds` to `60..1800`).
   - To run **indefinitely without timed reboot** while keeping hang protection, update `deadline_worker()` so it continues petting the Gunyah WDT (`wdt(0x86000007u, 0, 0)`) in a loop instead of exiting to `zorn26_reset_prearmed_recovery()` when `finish_counter` expires (and ensure `zorn26_platform_recovery_ready()` stays `true`).
3. **GPU Early-Boot Gate (Critical Coupled Check)** ([native/ios26/board/include/ZornGpuEarly252.h](../native/ios26/board/include/ZornGpuEarly252.h)):
   - `zorn_gpu_early_mode252()` currently hard-checks **`seconds != 300`**, `zorn_wdt == 1`, and `zorn26_prearmed_recovery == 1`.
   - If you change `zorn26_trial_seconds` away from `300` without relaxing this check in `ZornGpuEarly252.h`, the GPU/CDC early worker will refuse to start.
4. **Baseband MPSS Timed Stop (`zmstop`)** ([drivers/ZornAudio/ZornMpssStorage.inc](../drivers/ZornAudio/ZornMpssStorage.inc), [drivers/ZornAudio/ZornMpssBoot.inc](../drivers/ZornAudio/ZornMpssBoot.inc), [scripts/package-zorn-ios26-boot.py](../scripts/package-zorn-ios26-boot.py)):
   - Default boot args include `zmstop=180`. `ZornMpssStorage.inc` enforces `30 <= zmstop <= 180` (`ZornMpssBoot.inc` allows up to `3600`), after which MPSS is intentionally stopped.
   - For continuous cellular use without timed modem shutdown, remove or raise the `zmstop` timeout check in `ZornMpssStorage.inc` and `ZornMpssBoot.inc` and update `DEFAULT_BOOT_ARGS_TEMPLATE` in `package-zorn-ios26-boot.py`.

After editing any of the C/C++ files above, rebuild the kernel and repack `boot.img` (Step 6).

### 2. Adjusting or Removing the Speaker & Earpiece `<= 30%` Gain Ceiling

> **Hardware Safety Warning:** The dual SIA9187 speaker amplifiers and earpiece currently run **without** the stock Android/Xiaomi IV-sense thermal and diaphragm-excursion protection loops. Raising output above `30%` (especially near `100%`) can **permanently burn out the speakers/earpiece/PAs** or cause hearing damage when held to your ear. Raise these ceilings only at your own risk, in small increments.

All **three** independent clamping layers must be updated together and rebuilt:

| Layer | File | Symbols & Current `30%` Values | Notes |
| --- | --- | --- | --- |
| 1. CoreAudio Userland HAL | [native/audio/ZornAudioPlugIn.c](../native/audio/ZornAudioPlugIn.c) | `kMaxGain = 0.30f` (speakers), `kMaxReceiverGain = 0.30f` (earpiece) | Linear multiplier at 100% iOS volume (`0.30f` = `-10.46 dB`; full scale = `1.0f`). Rebuilt into `ZornAudioBundle26.h` during `--stage xnu` / `--stage all`. |
| 2. Kernel PCM Mix Clamp | [drivers/ZornAudio/ZornAudioAbi.h](../drivers/ZornAudio/ZornAudioAbi.h) & [drivers/ZornAudio/ZornAudioProbe26.cpp](../drivers/ZornAudio/ZornAudioProbe26.cpp) | `ZORN_AUDIO_MAX_SAMPLE_S16 = 9830`, `ZORN_AUDIO_MAX_RECEIVER_S16 = 9830` | Hard per-sample int16 clamp (`9830 / 32767 = 30.00%`; full int16 scale = `32767`). Shared by both HAL and kernel mixer. |
| 3. VoLTE/VoNR Call Downlink (ADSP VCPM Gain) | [drivers/ZornAudio/ShengAudioReach.h](../drivers/ZornAudio/ShengAudioReach.h), [drivers/ZornAudio/ShengAudioReach.c](../drivers/ZornAudio/ShengAudioReach.c), [drivers/ZornAudio/ZornAudioProbe26.cpp](../drivers/ZornAudio/ZornAudioProbe26.cpp) | `AR_GAIN_Q13_30PCT = 0x099Au` | Q13 fixed-point gain (`0x2000` = `1.0` unity / 100%; `0x099A` = `2458 / 8192 ≈ 30.0%`). Clamped in `ar_config_voice_rx_stream()` and passed in `ZornAudioProbe26.cpp`. |

After modifying these constants, rerun Step 6 (`--stage all --package`) so both `ZornAudio.driver` (`ZornAudioBundle26.h` + its fresh CDHash in `extended-trustcache.bundle`) and the `ZornAudio` kernel objects are rebuilt together.

---

## DMCA & Redistribution Notice

Keep all proprietary inputs (`iPhone18,1_26.6.2_23G90_Restore.ipsw`, extracted K80 vendor firmware) and all generated build products (`boot.img`, `payload.img`, `kernel.macho`, `ios26-root.hfsx`, `trustcache`) strictly in your local workspace. Do **not** upload, share, or redistribute them.
