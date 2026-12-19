# UniXNU-zorn

[简体中文](README_CN.md)

UniXNU device repository for the Redmi K80 (`zorn`, SM8650-AB, 12 GB + 256 GB). **iOS 26.6.2 (23G90) is the active port** for Adreno 750 GPU, Metal, display presentation and FT3683 touch. The iPadOS 17 GPU port is retired. [iOS 26 mainline and evidence](docs/ios26-mainline.md) · [Historical OS ports](docs/archived-os.md)

## Current evidence

On iOS 26.6.2, v572 sustained ordinary presentation at 2‑TE for 552.84 seconds after the operator cue. Each of 552 consecutive windows recorded 60–61 display interface scans. The operator reported stable responsiveness and returned to TWRP. Physical UI FPS and full Metal and touch acceptance remain open. [Device receipt](docs/evidence/k80-gpu-v572-manual-end-device-2026-11-22.json)

On persistent HFSX Data (`hfs-nopersona-lsd-r245-apps-wp`), all 48 stock iOS 26.6.2 system apps install and persist across boots (`MigrationInfo.plist`, Boot 2 `nstg=3/0/0/0/0`) alongside dynamic Lock Screen wallpaper (`ZornPosterInit26`), WCN7850 Wi-Fi, upstream AdrenoMetal/Turnip GPU, and SM8650 ADSP/Glink/AudioReach + dual CS35L43 speaker audio with CoreAudio HAL volume slider & hardware button control (`<= 30%` speaker safety clamp; operator-confirmed). [iOS 26 mainline](docs/ios26-mainline.md)

On `hfs-nopersona-lsd-r253-perf-geni-irq-fix` (`--zorn-perf-dvfs`), SM8650 4-cluster CPU DVFS with TSENS thermal guard, Adreno 750 GMU HFI DCVS (up to 903 MHz), coherent framebuffer acquire skip, and hardware QUP1 SE4 GENI SE DMA SPI (12 MHz) + TLMM GPIO 162 falling-edge interrupt touch (`~135 Hz`, 0 retries, `1.34–1.42 ms`/frame) are verified on device with peak `97.2 FPS`, `0` fatal GPU ring stops (`stop=0/0/0 hb=0`), and `46.5°C / 45.1°C` idle CPU/GPU temperatures (operator-confirmed).

On `hfs-nopersona-lsd-r286-native-metal-r3-avg-low-fps`, Route 3 NativeMetal (replacing metal2vulkan/Turnip with `ZornMetalBundleData` + `AdrenoMetal` scheduled present + `WaitFence` fast path + Adreno 750 LLCC `GPU`/`GPUHTW` activation), WB GPU BO pool, efficiency-first SM8650 CPU/GPU DVFS (`kneeKhz=2265/2496/2592 MHz`, smooth thermal mitigation up to 105°C TSENS stop, instant 903 MHz GPU burst ramp with 231 MHz idle), and clean watchdog speaker mute are verified on device with `0 GPUERR`, `0` thermal reboots, `100%` `WaitFence` fast-path hit rate, peak `100.1 FPS`, sustained scrolling `70–97.5 FPS` (`lw=1.36–2.69 ms`), ProMotion `10 FPS` idle, and Liquid Glass + dynamic wallpaper working.

On `hfs-nopersona-lsd-r384-free-wakeup-poster60`, DPU SMMU 1-scan zero-copy direct scanout (`zc=80000003`), scoped v1 imports, in-ring `CP_SMMU_TABLE_UPDATE`, Route 3 NativeMetal V2 (`GMEM5_FB` + `CA_FORCE_TRIPLE_BUFFERED_LATENCY` + `ca-free-wakeup`), and 60 Hz active-compositing poster pacing are verified on the automated swipe benchmark (`scored 79.64 wall / 82.81 fps`: `left 90.88`, `right 93.31`, `notification 79.14`, `control 67.67`) with `0 GPUERR`, `<= 70.9°C` GPU, and `<= 81.7°C` CPU.

## Upstream integration

The r395 candidate stages NativeMetal mainline at `13855c6`. The r394 device baseline recorded real `SwapWait` with three-buffer zero-copy and scored 94.29 wall / 98.68 FPS. The candidate has an offline arm64e plugin build. Device results still refer to r394. [Upstream audit and r395 build commands](docs/ios26-upstream-r395.md)

## Repository layout

- `native/`, `soc/sm8650/`, `patches/` and `scripts/` contain the kernel integration, board resources and build and verification tools.
- **NativeMetal (Route 3)** uses a pinned archive from UniXNU's NativeMetal mainline. The K80 build script applies the board's ABI v1, backboardd and Adreno 750 adaptations in the build output. [Build script](scripts/build-zorn-native-metal-r3.py) · [Source and link checks](docs/ios26-frame-pipeline.md#nativemetal)
- `board.toml`, `configs/`, `profiles/os/`, `feeds.toml` and `unixnu.lock` define the format-2 inputs. Select `ios-26.6.2-23G90` explicitly for the active profile. The catalog default still resolves the historical iPadOS 17 configuration.
- [porting.toml](porting.toml) records the device scope. `docs/evidence/` holds exact input and run summaries.
- [uefi-zorn](https://github.com/kerrinz/uefi-zorn) supplies the board firmware, BootShim, menu and image packing tools.

## Build and protection

Start with the [iOS 26 build and evidence guide](docs/build-and-debug.md) and [device rules](AGENTS.md). The guide includes the format-2 preflight, the exact native build inputs and the verified offline packaging command. See the [UniXNU device repository guide](https://unixnu.com/zh/porting/device-repository).

The target is `92988a43` / `zorn` / slot A with dedicated 64 GiB `unixnu` storage. Device runs require a fresh exact manifest, independent watchdog, Recovery identity and full BCB readback. Android, the retained iPadOS system and Data have explicit protected windows. [Storage map and safeguards](docs/storage-unixnu64.md)

Most new code uses [BSD-2-Clause-Patent](LICENSE). PMGR retains its [MIT license](native/pmgr/LICENSE.MIT); the Linux-derived Iris video queue and `drivers/QcomIris/` retain [GPL-2.0-only](drivers/QcomIris/LICENSE). Apple images, vendor binaries, private keys and generated boot images stay in the local workspace.
