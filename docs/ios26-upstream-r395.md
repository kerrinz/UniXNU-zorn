# r395 upstream audit for iOS 26.6.2 (23G90)

The audit used UniXNU `036dcad..39364ec`, NativeMetal `9ab2d5a..13855c6`, and UniXNU-sheng `63880c7`. The r394 device baseline is UniXNU-zorn `44c2084` with uefi-zorn `bc86cbe`.

| Area | Upstream inputs | K80 disposition |
| --- | --- | --- |
| NativeMetal mainline | UniXNU `c4e84d0`, `4a8355f`, `8b2a8d4`, `2045356`. NativeMetal `c21ae7a` (PR #76), `9d5e61e`, `14182e4`, `b182a7f`, `d5da411`, `1a57de7`, `677cdbb`, `91d38c1`, `13855c6` (PR #79). | `scripts/build-zorn-native-metal-r3.py` extracts the exact Git revision. It uses upstream iOS Rust and SDK guards, the iOS `_MTLDevice` superclass, backboardd detection and weak Mesa tuning hooks. K80 keeps its transport ABI v1, scoped imports, `GMEM5_FB`, skipped CP-protected register writes, small-target `TILE6_3` option at ≤65,536 pixels, and compact `K80NM prof`. |
| Hybrid page tables | UniXNU `f7ea553`, `4a8355f`, `6c6f836`, `9b8bf49`. See `scripts/unixnu/{config,kernel}.py`, `patches/xnu-12377/arm64-bcm2837-16k-option.patch`, `scripts/patch-xnu-entry-probe.py` and `scripts/build-fileset-release-reference.py`. | `configs/zorn_ios26_defconfig` explicitly selects the upstream 16 KiB CPU option. The 23G90 source release already emits and checks `PGSHIFT=14` for `ARM64_ZORN`, with 4 KiB GPU and DPU SMMU mappings. The BCM2837 conversion, bindfs overlap fix, entry probe and fileset reference stubs belong to other build routes. The iPadOS 17 route resolves to 4 KiB CPU pages. |
| GPU, compiler and DPU | UniXNU `b24d83f` / `6c8423f`. NativeMetal `cd648ca` (PR #78), `0f69533`, `4e2c112`, `c4bb57a`, `95d7462`. Sheng `80f5551`. | Mainline supplies the AIR v6 frontend and the PM4 SYSMEM barrier, MRT dirty mask, fast chaining and IOVA fallback changes. The optional ir3 build stages the subgroup reduction, integer multiply and preamble dedup patches from `6c8423f`. The upstream WindowServer async hooks and large-UMA pool increases target macOS. Sheng's DPU9 diagnostics use a different scanout driver. K80 retains its own `ZornDpuSmmu26.h`, `ZornScanWriter26.inc`, 1024 MiB kernel GPU pool and 33 ms poster interval. Adoption of the generic XNU series needs a separate rebuild against the pinned ZORN kernel tree. |
| Apple services | UniXNU `873c1c8`, `30665d0`, `1b805fd`, `2045356`. See `scripts/apple-auth-compat/`, `scripts/build-boot-runtime.py`, `scripts/{music-bridge,airdrop-compat,corefp-helper}/` and `tests/macos/test_airdrop_compat.py`. | Apple ID, Anisetted, APNs and the `/usr/lib` and `/usr/libexec` addon mounting are upstream's iOS-facing path for iPadOS 27. That service integration is outside this 23G90 candidate. The Music bridge, IDS/AirDrop shims and CoreFP staging changes target upstream's macOS compatibility runtime. The 16 KiB AirDrop test builds the macOS target. |
| CI, firmware options and Data | UniXNU `400ef2f`, `8f13280`, `5bb4488`. See `scripts/unixnu/{runtime,bootimg,firmware}.py`, `scripts/sync-devices.py` and `.github/workflows/macos.yml`. | K80 CI checks source staging for the default and r394-compatible flags, with optional experimental flags. The existing private v371 repack now checks out the revision required by its verifier. The v4 embedded carrier and arbitrary `UNIXNU_DATA_GIB` require coordinated Data seed, kernel window, UFS header and packaging changes. The existing fresh iOS Data template already skips Setup Assistant. Upstream lab account creation and auto-login target macOS. K80's firmware uses its board map and does not require `UNIXNU_FIRMWARE_DEFINES` for RAM selection. |
| RAM variants | Sheng `bd1fc66` (pins uefi-sheng `e0dcc11`) and `6631a6b`, including `scripts/build-uefi-sheng.sh` and `scripts/package.sh`. | Sheng selects a fixed 8/12/16 GiB table at build time. K80 `ZornBootMemoryDxe` already discovers ABL FDT memory nodes, subtracts both reservation sources, and adds eligible DRAM in GCD holes. The early map in `MemoryMapLib.c` is board-specific. The nominal 12 GiB DTS, 8 GiB qualified XNU window and 16 GiB ceiling on additional DXE mapping represent different limits. Extra K80 SKUs still need their own FDT and boot evidence. |

The original K80 Data recipe couples the 4 GiB HFSX image to its seed hash, compiled backing-store bounds and restored on-disk header. A different size would require a new layout and a separate candidate. [K80 storage layout](storage-unixnu64.md)

## Offline plugin build

Run from the workspace root with the pinned NativeMetal Git objects available locally. The baseline uses the existing K80 Mesa compiler archives and the local arm64e Rust toolchain. The offline build used iPhoneOS SDK 27.0 and targeted iOS 26.0.

```sh
ZORN_METAL_SCOPED_V1=1 ZORN_METAL_GMEM5_FB=1 ZORN_METAL_TILE64K=1 \
ZORN_METAL_CA_TRIPLE=1 ZORN_METAL_CA_FREE_WAKEUP=1 \
python3 -B UniXNU-zorn/scripts/build-zorn-native-metal-r3.py
```

Add `--stage-only` to check the pinned source and selected board replacements without the SDK or compiler. Add `ZORN_METAL_MAINLINE_IR3=1` to the full build environment for an independent Mesa compiler build. That variant uses the existing K80 Mesa source snapshot and the three pinned patches. Its linked bundle and `ZornMetalBundleData.o` go under `mainline-ir3/native-metal-r3/`. Both variants are under `out/zorn/native-metal-13855c6/`.

For the writable-kernel link, set `ZORN_METAL_OBJ` to the chosen `native-metal-r3/ZornMetalBundleData.o` and use that build's `trust.json` when assembling the matching package inputs. Keep the final directory named `native-metal-r3` when overriding `ZORN_METAL_OUT` so the packer's Route 3 check recognizes it.

Both plugin variants passed the offline compiler, link, arm64e and local signature checks. The default candidate uses the baseline Mesa archives to isolate the NativeMetal revision as a variable. Package r395 with the baseline plugin first and keep the ir3 build for a separate comparison against the r394 SwapWait and scanout results. Device qualification is pending.

[Upstream page-table guide](https://unixnu.com/porting/page-tables) · [K80 frame pipeline](ios26-frame-pipeline.md)
