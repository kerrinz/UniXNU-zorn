# UniXNU-zorn

[English](README.md)

红米 K80（`zorn`，SM8650-AB，12 GB / 16 GB + 256 GB+）的 UniXNU 设备仓库。**当前主线为 iOS 26.6.2（`23G90`，`iPhone18,1` / `V53AP`）**；历史 iPadOS 17.7.11（`21H461`）适配已退役。[iOS 26 主线](docs/ios26-mainline.md) · [历史 OS 适配记录](docs/archived-os.md)

## 当前已验证能力（截至 `r539`）

- **显示、GPU 与触控**：主线 Route 3 [NativeMetal](scripts/build-zorn-native-metal-r3.py)（基于官方 `UniXNU/NativeMetal`）、DPU SMMU 三缓冲直扫零拷贝（`zc=80000003`）、液态玻璃、锁屏动态壁纸（`ZornPosterInit26`）、FT3683 硬件 SPI+中断触控（`~135 Hz`）、点亮唤醒（Tap-to-Wake），持久化 HFSX Data 上 48 个原厂系统 App 正常保留。
- **Wi-Fi**：WCN7850（`drivers/Ath12kWifi` 子模块，`ath12k` + `wpa_supplicant`）。
- **蜂窝与电话（`r513–r539`）**：SM8650 MPSS/IPA/GSI 5G/4G 流量（`en1`）、4G/5G 信号格数显示、VoLTE/VoNR IMS 注册（`IMSDCM 0x302`，`IMSA registration=2 technology=1 sms=2 voice=2`），**`r539` 已真机验证双向 VoLTE/VoNR 通话**——WCD9395 SoundWire 麦克风上行（`AMIC3 -> ADC2 -> TX_MACRO DEC0 -> CODEC_DMA`）与 AudioReach VCPM 听筒下行（`TDM-LPAIF-RX-SECONDARY`，`≤ 30%` 限幅）。（待完善：通话中免提切换、开机未拖动铃声滑块前的拨号主页键盘音。）
- **音频**：SM8650 ADSP/Glink/AudioReach + 双 SIA9187 PA 扬声器与 `"Receiver"` 听筒 CoreAudio HAL，双侧均执行硬件/HAL **`≤ 30%`** 硬限幅。

## 需要准备什么

构建与测试仅依赖**官方 `UniXNU` 主仓库**、`UniXNU-zorn` 和 `uefi-zorn`，**不依赖 `UniXNU-houji`、`UniXNU-caihong` 等其他机型仓库**。

1. **设备**：已解锁 Bootloader 的 **Redmi K80（`zorn`，SM8650-AB，槽位 `_a`）**、可用的 Recovery（支持 `adb` / `fastboot`）和 USB-C 数据线。
2. **iOS 系统输入（二选一）**：
   - 官方 **`iPhone18,1`（`V53AP`）iOS 26.6.2（`23G90`）恢复镜像（`iPhone18,1_26.6.2_23G90_Restore.ipsw`）**（首次安装及本机提取基带资源时使用）；**或**
   - 对应的 **iOS 26.6.2（`23G90`）** 预构建系统卷 / 持久化 Data 数据卷（复用既有安装时使用）。
3. **代码仓库**（克隆到同一父目录）：
   - 官方 `UniXNU`（CI 与预检锁定提交：`39364ec9148c9d761b64ca0d9921b1d45ea25c18`）
   - `UniXNU-zorn`（带 `--recursive` 拉取 `drivers/Ath12kWifi` 子模块）
   - [uefi-zorn](https://github.com/kerrinz/uefi-zorn)（板级固件、BootShim、菜单模板与打包工具）
   - 仅在需要重编 3 MiB UEFI FD 时，才需准备 `Mu-Silicium`、`EDK II` 及本机提取的 SM8650 DXE。
4. **宿主机工具**：macOS（Xcode 与命令行工具）、Python 3.11+、`clang`、`llvm-objcopy`、`llvm-nm`、`dtc`、`mtools`、`adb`、`fastboot`。

## 如何构建

遵循官方 [UniXNU 设备仓库规范](https://unixnu.com/zh/porting/device-repository)与[打包脚本规范](https://unixnu.com/zh/porting/packaging)。

### 1. 拉取仓库

```sh
git clone https://github.com/UniXNU/UniXNU.git
git -C UniXNU checkout 39364ec9148c9d761b64ca0d9921b1d45ea25c18
git -C UniXNU submodule update --init drivers/RamBlock drivers/QcomBaseband kits/ArmSmmu4K kits/XnuPrelink
git clone --recursive https://github.com/kerrinz/UniXNU-zorn.git
git clone https://github.com/kerrinz/uefi-zorn.git
```

### 2. 运行主机自测与格式 2 预检

```sh
bash UniXNU-zorn/scripts/check-zorn-host.sh
bash UniXNU-zorn/scripts/check-package-profiles.sh "$PWD/out/profile-check"
python3 UniXNU/scripts/porting-record.py check --device UniXNU-zorn
dtc -I dts -O dtb -i UniXNU-zorn/soc/sm8650/dts -o "$PWD/out/zorn.dtb" UniXNU-zorn/dts/zorn.dts
```

### 3. `iOS 26.6.2 (23G90)` 合规从零构建与打包流程

完整端到端步骤请见 **[Redmi K80 iOS 26.6.2 (23G90) 从零构建与上机指南](docs/ios26-from-scratch-guide.md)**（涵盖 `scripts/extract-k80-firmware.py` 机内固件只读提取、`scripts/prepare-zorn-ios26-install.py` IPSW → HFSX 根镜像 / PID 1 / `SHNGDATA` 数据头、`scripts/inspect-k80-device-geometry.py` 按机 GPT 几何绑定、`scripts/build-zorn-ios26-uefi.py` UEFI 三件套源码构建、内核 + NativeMetal 从零编译打包与纯 RAM 上机）。

全新的从零构建链（`scripts/build-zorn-ios26-kernel.py`、`scripts/build-zorn-ios26-adt.py`、`scripts/package-zorn-ios26-boot.py`）会自动按 `profiles/os/ios-26.6.2-23G90/from-scratch-upstreams.json` 锁定拉取公开开源上游，**仅在构建时**从用户本地输入注入闭源固件并动态生成 `ZornAudioBundle26.h`，**零依赖** `UniXNU-houji`、`v371`、`r473` 或任何预构建 `.o` 缓存。

用户需自备的外部输入：
- 官方 **`iPhone18,1_26.6.2_23G90_Restore.ipsw`**（或对应的 OS/Data 数据卷）：用于提取 Mav25 基带固件与原厂静态 trustcache（`--ipsw`）。
- 从本人 K80 真机提取的专有固件：GPU（`gmu_gen70900.bin`、`gen70900_sqe.fw`、`gen70900_aqe.fw`、`gen70900_zap.mbn`，通过 `--gpu-fw`）、Wi-Fi（`amss.bin`、`m3.bin`、`board-2.bin`、`regdb.bin`，通过 `--wifi-fw`）、Iris 视频（`vpu33_4v.mbn`，通过 `--iris-fw`）。
- 可选的本地根镜像 overlay 清单（`--root-overlay-receipt`）：在构建时生成 `ZornRootReadPages447.inc`（未传时默认生成空 `Pages<0>` overlay）。
- 基于官方 `UniXNU` / `uefi-zorn` 构建的启动组件：`UniXNU.efi`（`--boot-efi`）、`DarwinBoot26.efi`（`--darwinboot-efi`）与 3 MiB `SILICIUM_UEFI.fd`（`--uefi-fd`）。
- 宿主机工具：Xcode（iPhoneOS SDK）、GNU `bison >= 3.x`、Python 3.11+、`openssl`、`mtools`。

```sh
# 1) 从零编译并链接 ~101 MB 的 kernel.macho（1,595 对象，0 未定义符号）
#    仅做链接烟雾测试可传 --dev-root-policy；真实根卷请传 --root-image 或 --root-policy-receipt。
python3 -B UniXNU-zorn/scripts/build-zorn-ios26-kernel.py \
  --out "$PWD/out/zorn-ios26-from-scratch" \
  --unixnu "$PWD/UniXNU" \
  --ipsw "$PWD/iPhone18,1_26.6.2_23G90_Restore.ipsw" \
  --gpu-fw /path/to/k80-gpu-fw \
  --wifi-fw /path/to/k80-wifi-fw \
  --iris-fw /path/to/vpu33_4v.mbn \
  --root-policy-receipt /path/to/signed-root-policy-input.json \
  --stage all --jobs 4

# 2) 单入口组装 extended-trustcache.bundle、kernel.macho.adt、unixnu.toml、192 MiB payload.img 与 boot.img
python3 -B UniXNU-zorn/scripts/build-zorn-ios26-kernel.py \
  --out "$PWD/out/zorn-ios26-from-scratch" \
  --unixnu "$PWD/UniXNU" \
  --ipsw "$PWD/iPhone18,1_26.6.2_23G90_Restore.ipsw" \
  --boot-efi /path/to/UniXNU.efi \
  --darwinboot-efi /path/to/DarwinBoot26.efi \
  --uefi-fd /path/to/SILICIUM_UEFI.fd \
  --stage package
```

（若面向既有 Preboot 分区，可传入 `--boot-manifest-hash <96位十六进制>`；在 `--stage all` 时也可附加 `--package` 一次完成打包。）

### 4. 官方打包入口与板级组件构建

`scripts/package.sh` 原样同步自官方 `UniXNU/templates/package.sh`：

```sh
UniXNU-zorn/scripts/package.sh --os ios-26.6.2-23G90 --no-deps --check --out "$PWD/out/check"
```

各板级组件构建入口（仅依赖官方 `UniXNU`）：
- **NativeMetal（Route 3）**：`python3 -B UniXNU-zorn/scripts/build-zorn-native-metal-r3.py --stage-only`
- **CoreAudio HAL（`ZornAudio.driver`）**：`UniXNU-zorn/native/audio/build-zorn-audio-hal.py`
- **K80 音频与 MPSS GLINK/IPA 对象**：`UniXNU-zorn/scripts/build-zorn-audio.py --with-mpss`（使用仓库内置 `drivers/ZornAudio/QcomGlink.c`）
- **QcomBaseband K80 转换**：`UniXNU-zorn/scripts/prepare-zorn-baseband.py`
- **K80 iOS 26 ADT 生成器**：`UniXNU-zorn/scripts/build-zorn-ios26-adt.py`
- **UEFI FD 与启动镜像封装**：见 [uefi-zorn README](https://github.com/kerrinz/uefi-zorn/blob/main/README_CN.md)（`make-zorn-payload.py`、`package-zorn-boot.py`）。

> **`scripts/package.sh` profile 说明**：历史 `ipados-17.7.11-21H461` profile 可直接通过 `scripts/package.sh` 构建；主线 `ios-26.6.2-23G90` 请使用上方合规从零构建链（`scripts/build-zorn-ios26-kernel.py`），所有闭源固件、编译期二进制数组（`ZornAudioBundle26.h`）与预构建对象均严格排除在 Git 之外。

## 如何上机

目标为 **`zorn` / 槽位 `_a`**，使用独立的 **64 GiB `unixnu` 分区**（详见[存储边界与保护](docs/storage-unixnu64.md)）。**严禁将 iOS 原始镜像刷入 Android `userdata` 或 `boot`。**

1. 在 Recovery（`adb`）下确认电池温度 `≤ 36.3°C`，并备份完整 8192 字节 `misc` 分区及其 SHA-256。
2. 仅将 `boot-recovery` BCB 写入 `misc` **前 864 字节**，确保超时或异常时自动回到 Recovery。
3. 重启到 bootloader（`adb reboot bootloader`），核验 `fastboot getvar current-slot` 为 `a`。
4. 在引导前提前启动 USB CDC 串口日志记录。
5. 仅执行 **`fastboot boot boot.img`**（临时 RAM 引导，**严禁 `fastboot flash`**）。
6. 到达 `zorn26_trial_seconds` / 看门狗自动回 Recovery 后，校验 `misc` 8192 字节 SHA-256 与备份一致（如有差异则按前 864 字节恢复）。

硬件安全约束：扬声器与听筒（`Receiver`）输出上限均为 `≤ 30%`，切换 `kPinSpkSw` 前先静音双路 PA。 如需更改或解除 300 秒看门狗定时重启（`zorn26_trial_seconds` / `ZornGpuEarly252.h` / `zmstop` 联动）或三层 `≤ 30%` 扬声器/听筒增益上限，请参阅 [可选自定义：看门狗与音频限幅说明](docs/ios26-from-scratch-guide.md#optional-customization-watchdog-timed-reboot--speakerearpiece-gain-limit)（含硬件烧毁与无自动回 Recovery 风险提示）。

## 目录结构

- `board.toml`、`configs/`、`profiles/os/`、`feeds.toml`、`unixnu.lock`、`dts/`、`soc/sm8650/`：格式 2 板级输入。请显式传入 `--os ios-26.6.2-23G90`（默认值保留历史 iPadOS 17.7.11）。
- `drivers/ZornAudio/`：SM8650 ADSP/AudioReach/SIA9187 音频、内置 BSD-2-Clause-Patent `QcomGlink.c`/`QcomQrtr.c`（`8/64`）与 MPSS/IPA/IMS（`ZornMpss*.inc`）。
- `drivers/Ath12kWifi/`：WCN7850 Wi-Fi 子模块。
- `native/`、`patches/`、`scripts/`、`tests/`：内核适配、主机单测（`scripts/check-zorn-host.sh`）、构建与校验工具。
- `porting.toml` 与 `docs/evidence/`：结构化移植记录与实测证据。
- `proprietary-files.txt`：需用户自行准备的外部输入清单（仓库不分发任何专有文件）。

## 许可与合规

新增代码主要使用 [BSD-2-Clause-Patent](LICENSE)；PMGR 保留 [MIT](native/pmgr/LICENSE.MIT)；源自 Linux 的 Iris 视频队列与 `drivers/QcomIris/` 保留 [GPL-2.0-only](drivers/QcomIris/LICENSE)。

> **重要提示（严禁传播构建产物）：** **请勿分享、发布或传播任何构建镜像及衍生产物**（包括 `boot.img`、`payload.img`、`kernel.macho`、系统卷 / Data 数据卷、`trustcache`、`kernelcache`、Apple IPSW、高通/小米专有固件及私钥等），否则可能违反《数字千年版权法》（DMCA）及相关著作权法律法规。所有专有输入与构建产物必须仅保留在本地工作区，`.gitignore` 已默认排除。
