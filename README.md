# UniXNU-zorn

[简体中文](README_CN.md)

UniXNU device repository for the **Redmi K80 (`zorn`, SM8650-AB, 12 GB / 16 GB + 256 GB+)**. **iOS 26.6.2 (`23G90`, `iPhone18,1` / `V53AP`)** is the active port. The historical iPadOS 17.7.11 (`21H461`) port is retired. [iOS 26 mainline](docs/ios26-mainline.md) · [Historical OS ports](docs/archived-os.md)

## Verified status (through `r539`)

- **Display, GPU & touch**: Route 3 [NativeMetal](scripts/build-zorn-native-metal-r3.py) (from official `UniXNU/NativeMetal` mainline), 3-buffer zero-copy DPU SMMU direct scanout (`zc=80000003`), Liquid Glass, dynamic Lock Screen wallpaper (`ZornPosterInit26`), FT3683 hardware SPI+IRQ touch (`~135 Hz`), Tap-to-Wake, and all 48 stock system apps on persistent HFSX Data.
- **Wi-Fi**: WCN7850 via the `drivers/Ath12kWifi` submodule (`ath12k` + `wpa_supplicant`).
- **Cellular & telephony (`r513–r539`)**: SM8650 MPSS/IPA/GSI 5G/4G data (`en1`), 4G and 5G signal bars, VoLTE/VoNR IMS registration (`IMSDCM 0x302`, `IMSA registration=2 technology=1 sms=2 voice=2`), and **two-way VoLTE/VoNR voice calls verified on hardware (`r539`)** — WCD9395 SoundWire microphone uplink (`AMIC3 -> ADC2 -> TX_MACRO DEC0 -> CODEC_DMA`) and AudioReach VCPM receiver downlink (`TDM-LPAIF-RX-SECONDARY`, `<= 30%` cap). (Known remaining items: speakerphone toggle during calls and dialer keypad tone before dragging the ringer slider.)
- **Audio**: SM8650 ADSP/Glink/AudioReach + dual SIA9187 PA speakers and `"Receiver"` earpiece CoreAudio HAL, both hardware/HAL capped at **`<= 30%`**.

## Prerequisites

You only need the **official `UniXNU` repository** alongside `UniXNU-zorn` and `uefi-zorn` — sibling device repositories (such as `UniXNU-houji` or `UniXNU-caihong`) are **not** required.

1. **Device**: Bootloader-unlocked **Redmi K80 (`zorn`, SM8650-AB, slot `_a`)** with Recovery (`adb` / `fastboot`) and a USB-C data cable.
2. **iOS system input (either / or)**:
   - Official **`iPhone18,1` (`V53AP`) iOS 26.6.2 (`23G90`)** restore image (`iPhone18,1_26.6.2_23G90_Restore.ipsw`) for a fresh install and local baseband asset extraction; **OR**
   - The corresponding pre-generated **iOS 26.6.2 (`23G90`)** OS / persistent Data volumes when reusing an existing installation.
3. **Repositories** (cloned into the same parent directory):
   - Official `UniXNU` (pinned in CI / preflight: `39364ec9148c9d761b64ca0d9921b1d45ea25c18`)
   - `UniXNU-zorn` (with `--recursive` for `drivers/Ath12kWifi`)
   - [uefi-zorn](https://github.com/kerrinz/uefi-zorn) (board firmware, BootShim, menu template, packers)
   - `Mu-Silicium` + `EDK II` + your own K80 SM8650 DXE inputs **only** if rebuilding the 3 MiB UEFI FD
4. **Host tools**: macOS with Xcode & Command Line Tools, Python 3.11+, `clang`, `llvm-objcopy`, `llvm-nm`, `dtc`, `mtools`, `adb`, `fastboot`.

## How to build

Follow the official [UniXNU device repository](https://unixnu.com/zh/porting/device-repository) and [packaging](https://unixnu.com/zh/porting/packaging) layout.

### 1. Clone workspace

```sh
git clone https://github.com/UniXNU/UniXNU.git
git -C UniXNU checkout 39364ec9148c9d761b64ca0d9921b1d45ea25c18
git -C UniXNU submodule update --init drivers/RamBlock drivers/QcomBaseband kits/ArmSmmu4K kits/XnuPrelink
git clone --recursive https://github.com/kerrinz/UniXNU-zorn.git
git clone https://github.com/kerrinz/uefi-zorn.git
```

### 2. Run host checks and format-2 preflight

```sh
bash UniXNU-zorn/scripts/check-zorn-host.sh
bash UniXNU-zorn/scripts/check-package-profiles.sh "$PWD/out/profile-check"
python3 UniXNU/scripts/porting-record.py check --device UniXNU-zorn
dtc -I dts -O dtb -i UniXNU-zorn/soc/sm8650/dts -o "$PWD/out/zorn.dtb" UniXNU-zorn/dts/zorn.dts
```

### 3. From-scratch `iOS 26.6.2 (23G90)` kernel & boot image build (DMCA-compliant)

See the **[complete end-to-end from-scratch guide](docs/ios26-from-scratch-guide.md)** (covers firmware extraction via `scripts/extract-k80-firmware.py`, IPSW → HFSX root / PID 1 / `SHNGDATA` via `scripts/prepare-zorn-ios26-install.py`, per-device GPT geometry via `scripts/inspect-k80-device-geometry.py`, UEFI 3-piece build via `scripts/build-zorn-ios26-uefi.py`, kernel + NativeMetal build, and RAM-only boot).

The clean from-scratch pipeline (`scripts/build-zorn-ios26-kernel.py`, `scripts/build-zorn-ios26-adt.py`, `scripts/package-zorn-ios26-boot.py`) fetches pinned open-source upstreams from `profiles/os/ios-26.6.2-23G90/from-scratch-upstreams.json`, injects proprietary firmware **only at build time** from your local inputs, and generates `ZornAudioBundle26.h` at build time — with **zero dependency** on `UniXNU-houji`, `v371`, `r473`, or prebuilt `.o` caches.

User-supplied external inputs:
- Official **`iPhone18,1_26.6.2_23G90_Restore.ipsw`** (or pre-generated OS/Data volumes) for Mav25 baseband extraction and stock static trustcache (`--ipsw`).
- K80 device vendor firmware extracted from your own phone: GPU (`gmu_gen70900.bin`, `gen70900_sqe.fw`, `gen70900_aqe.fw`, `gen70900_zap.mbn` via `--gpu-fw`), Wi-Fi (`amss.bin`, `m3.bin`, `board-2.bin`, `regdb.bin` via `--wifi-fw`), and Iris video (`vpu33_4v.mbn` via `--iris-fw`).
- Optional local OS root overlay receipt (`--root-overlay-receipt`) to bind `ZornRootReadPages447.inc` at build time (defaults to an empty `Pages<0>` overlay).
- Official `UniXNU` / `uefi-zorn` boot artifacts: `UniXNU.efi` (`--boot-efi`), `DarwinBoot26.efi` (`--darwinboot-efi`), and 3 MiB `SILICIUM_UEFI.fd` (`--uefi-fd`).
- Host tools: Xcode (iPhoneOS SDK), GNU `bison >= 3.x`, Python 3.11+, `openssl`, `mtools`.

```sh
# Build the full ~101 MB from-scratch kernel.macho (1,595 objects, 0 undefined symbols)
# Use --dev-root-policy for link smoke tests, OR --root-image / --root-policy-receipt for a real root volume.
python3 -B UniXNU-zorn/scripts/build-zorn-ios26-kernel.py \
  --out "$PWD/out/zorn-ios26-from-scratch" \
  --unixnu "$PWD/UniXNU" \
  --ipsw "$PWD/iPhone18,1_26.6.2_23G90_Restore.ipsw" \
  --gpu-fw /path/to/k80-gpu-fw \
  --wifi-fw /path/to/k80-wifi-fw \
  --iris-fw /path/to/vpu33_4v.mbn \
  --root-policy-receipt /path/to/signed-root-policy-input.json \
  --stage all --jobs 4

# Assemble extended-trustcache.bundle, kernel.macho.adt, unixnu.toml, 192 MiB payload.img, and boot.img
python3 -B UniXNU-zorn/scripts/build-zorn-ios26-kernel.py \
  --out "$PWD/out/zorn-ios26-from-scratch" \
  --unixnu "$PWD/UniXNU" \
  --ipsw "$PWD/iPhone18,1_26.6.2_23G90_Restore.ipsw" \
  --boot-efi /path/to/UniXNU.efi \
  --darwinboot-efi /path/to/DarwinBoot26.efi \
  --uefi-fd /path/to/SILICIUM_UEFI.fd \
  --stage package
```

(Pass `--boot-manifest-hash <96-hex>` if targeting an existing Preboot volume, and pass `--package` with `--stage all` to run both in one invocation.)

### 4. Official packaging entrypoint & board components

`scripts/package.sh` is an unmodified copy of official `UniXNU/templates/package.sh`:

```sh
UniXNU-zorn/scripts/package.sh --os ios-26.6.2-23G90 --no-deps --check --out "$PWD/out/check"
```

Individual board component builders (all self-contained with official `UniXNU`):
- **NativeMetal (Route 3)**: `python3 -B UniXNU-zorn/scripts/build-zorn-native-metal-r3.py --stage-only`
- **CoreAudio HAL (`ZornAudio.driver`)**: `UniXNU-zorn/native/audio/build-zorn-audio-hal.py`
- **K80 Audio & MPSS GLINK/IPA objects**: `UniXNU-zorn/scripts/build-zorn-audio.py --with-mpss` (uses bundled `drivers/ZornAudio/QcomGlink.c`)
- **QcomBaseband K80 transform**: `UniXNU-zorn/scripts/prepare-zorn-baseband.py`
- **K80 iOS 26 ADT generator**: `UniXNU-zorn/scripts/build-zorn-ios26-adt.py`
- **UEFI FD & boot image packing**: see [uefi-zorn README](https://github.com/kerrinz/uefi-zorn#readme) (`make-zorn-payload.py`, `package-zorn-boot.py`).

> **Note on `scripts/package.sh` profiles**: `ipados-17.7.11-21H461` (historical profile) builds via `scripts/package.sh` directly. For `ios-26.6.2-23G90`, use the clean from-scratch pipeline above (`scripts/build-zorn-ios26-kernel.py`), which keeps proprietary firmware, compiled binary arrays (`ZornAudioBundle26.h`), and prebuilt objects strictly outside Git.

## How to boot on device

Target is **`zorn` / slot `_a`** using the dedicated **64 GiB `unixnu`** partition ([storage map and safeguards](docs/storage-unixnu64.md)). **Never flash raw iOS images to Android `userdata` or `boot`.**

1. Boot into Recovery (`adb`), verify battery temperature (`<= 36.3°C`), and save an 8192 B backup of `misc` plus its SHA-256.
2. Write the `boot-recovery` BCB **only to the first 864 bytes** of `misc` so any failure or trial timeout returns automatically to Recovery.
3. Reboot to bootloader (`adb reboot bootloader`) and verify `fastboot getvar current-slot` reports `a`.
4. Start USB CDC serial logging **before** booting.
5. Run **`fastboot boot boot.img`** (temporary RAM boot only — **never `fastboot flash`**).
6. After the device returns to Recovery (watchdog / `zorn26_trial_seconds`), verify the 8192 B `misc` SHA-256 matches your backup (restore the first 864 B if needed).

Hardware safety limits: both speaker and earpiece (`Receiver`) outputs are clamped at `<= 30%`, and both PAs are muted before toggling `kPinSpkSw`. For instructions and risks of adjusting or disabling the 300 s watchdog timed reboot (`zorn26_trial_seconds` / `ZornGpuEarly252.h` / `zmstop`) or the 3-layer `<= 30%` speaker/earpiece gain ceiling, see [Optional Customization](docs/ios26-from-scratch-guide.md#optional-customization-watchdog-timed-reboot--speakerearpiece-gain-limit).

## Repository layout

- `board.toml`, `configs/`, `profiles/os/`, `feeds.toml`, `unixnu.lock`, `dts/`, `soc/sm8650/`: format-2 board inputs. Select `ios-26.6.2-23G90` explicitly with `--os ios-26.6.2-23G90` (default remains the historical iPadOS 17.7.11 profile).
- `drivers/ZornAudio/`: SM8650 ADSP/AudioReach/SIA9187 audio, bundled BSD-2-Clause-Patent `QcomGlink.c`/`QcomQrtr.c` (`8/64`), and MPSS/IPA/IMS (`ZornMpss*.inc`).
- `drivers/Ath12kWifi/`: submodule for WCN7850 Wi-Fi.
- `native/`, `patches/`, `scripts/`, `tests/`: kernel adaptations, host unit tests (`scripts/check-zorn-host.sh`), build & verification tools.
- `porting.toml` and `docs/evidence/`: structured porting record and run receipts.
- `proprietary-files.txt`: external user-supplied input list (nothing proprietary distributed here).

## Licenses & DMCA compliance

Most new code is licensed under [BSD-2-Clause-Patent](LICENSE). PMGR retains [MIT](native/pmgr/LICENSE.MIT); Linux-derived Iris video queue and `drivers/QcomIris/` retain [GPL-2.0-only](drivers/QcomIris/LICENSE).

> **Important (Do Not Redistribute Build Artifacts):** Do **not** share, publish, or redistribute built images or derived artifacts (including `boot.img`, `payload.img`, `kernel.macho`, OS/Data volumes, `trustcache`, `kernelcache`, Apple IPSWs, Qualcomm/Xiaomi vendor firmware, and private keys). Doing so may violate copyright laws and the DMCA. Keep all proprietary inputs and generated build products strictly in your local workspace; `.gitignore` excludes them by default.
