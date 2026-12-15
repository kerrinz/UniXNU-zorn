# UniXNU-zorn

[English](README.md)

红米 K80（`zorn`，SM8650-AB，12 GB + 256 GB）的 UniXNU 设备仓库。**iOS 26.6.2（23G90）是当前主线**，覆盖 Adreno 750 GPU、Metal、显示呈现和 FT3683 触控。iPadOS 17 GPU 适配已退役。 [iOS 26 主线与证据](docs/ios26-mainline.md) · [历史 OS 适配记录](docs/archived-os.md)

## 当前验证范围

v572 在操作提示后持续保持 2‑TE 普通呈现 552.84 秒。552 个连续窗口各记录 60–61 次显示接口扫描。操作者确认流畅度基本维持开机水平，随后手动返回 TWRP。实际 UI 帧率、Metal 和触控完整验收仍待验证。[实机记录](docs/evidence/k80-gpu-v572-manual-end-device-2026-11-22.json)

持久化 HFSX Data 主线（`hfs-nopersona-lsd-r245-apps-wp`）已实机验证全部 48 个原厂 iOS 26.6.2 系统 App 安装与跨启动保留（`MigrationInfo.plist`、二次正常启动 `nstg=3/0/0/0/0`）、锁屏动态壁纸（`ZornPosterInit26`）、WCN7850 Wi-Fi、上游 AdrenoMetal／Turnip GPU 以及 SM8650 ADSP／Glink／AudioReach + 双 CS35L43 扬声器音频与音量条／物理音量键联动（`≤ 30%` 硬件保护上限）。[iOS 26 主线](docs/ios26-mainline.md)

性能与触控主线（`hfs-nopersona-lsd-r253-perf-geni-irq-fix`，`--zorn-perf-dvfs`）已实机验证 SM8650 四簇 CPU DVFS + TSENS 温控、Adreno 750 GMU HFI DCVS（最高 903 MHz）、一致性帧缓冲免刷缓存与硬件 QUP1 SE4 GENI SE DMA SPI（12 MHz）+ TLMM GPIO 162 负沿中断触控（`~135 Hz`、0 重试、`1.34–1.42 ms`/帧），交互窗口峰值 **`97.2 FPS`**、零致命 GPU 环停机（`stop=0/0/0 hb=0`）、静态待机温度回落至 `46.5°C / 45.1°C`（操作者确认跟手度与动画流畅度显著提升）。

Route 3 NativeMetal 与零拷贝主线（`r286`、`hfs-nopersona-lsd-r384-free-wakeup-poster60`）已实机验证 Adreno 750 LLCC `GPU`/`GPUHTW`、DPU SMMU 1-scan 直扫零拷贝（`zc=80000003`）、作用域化 v1 导入、环内 `CP_SMMU_TABLE_UPDATE` 切换、NativeMetal V2（`GMEM5_FB` + `CA_FORCE_TRIPLE_BUFFERED_LATENCY` + `ca-free-wakeup`）及 60 Hz 活跃壁纸限流：自动化滑屏基准综合达 **`79.64 wall / 82.81 fps`**（左滑 `90.88`、右滑 `93.31`、通知中心 `79.14`、控制中心 `67.67`），`0 GPUERR`，GPU 峰值 `<= 70.9°C`、CPU `<= 81.7°C`。

## 目录

- `native/`、`soc/sm8650/`、`patches/` 和 `scripts/` 存放内核集成、板级资源、构建与验证工具。
- **NativeMetal（Route 3）** 复用 [caihong 的 PadNativeMetal](https://github.com/breezeczz/UniXNU-caihong/tree/cc0a82ec2bb4796e007ac712348a45fdab13546a/drivers/PadNativeMetal)。[K80 构建脚本](scripts/build-zorn-native-metal-r3.py)在复制源码后应用板级适配。见[源码、生成目录与链接核验](docs/ios26-frame-pipeline.md#nativemetal)。
- `board.toml`、`configs/`、`profiles/os/`、`feeds.toml` 和 `unixnu.lock` 定义格式 2 构建输入。主线显式选择 `ios-26.6.2-23G90`，目录默认配置沿用历史 iPadOS 17 profile。
- [porting.toml](porting.toml) 记录整机适配范围，`docs/evidence/` 存放精确输入与试验摘要。
- [uefi-zorn](https://github.com/kerrinz/uefi-zorn) 提供板级固件、BootShim、菜单和镜像封装工具。

## 构建与保护

先阅读[构建和证据入口](docs/build-and-debug.md)及[设备规则](AGENTS.md)。构建指南提供格式 2 预检、主线原生构建输入和离线打包验证命令。[UniXNU 设备仓库指南](https://unixnu.com/zh/porting/device-repository)

目标为 `92988a43`／`zorn`／slot A，使用独立 64 GiB `unixnu` 分区。实机试验需要新清单、独立看门狗、现场核验 Recovery 和 BCB 整页读回。Android、保留的 iPadOS 系统和 Data 均有明确保护窗口。 [存储边界](docs/storage-unixnu64.md)

新增代码主要使用 [BSD-2-Clause-Patent](LICENSE)，PMGR 保留 [MIT 许可](native/pmgr/LICENSE.MIT)，源自 Linux 的 Iris 视频队列与 `drivers/QcomIris/` 保留 [GPL-2.0-only](drivers/QcomIris/LICENSE)。Apple 镜像、厂商二进制、私钥和生成镜像留在本地工作区。
