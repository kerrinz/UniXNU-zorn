# K80 iOS 26 构建与证据入口

当前 iOS 26.6.2（23G90）的显示基线是 v437 的双缓冲 2-TE 路径。v439 沿用这条路径，并通过串口报告完整 12 秒会话内的暂存和绘制耗时。v439 与 v440 用于暂存开启与关闭的对照。 [主线与最新结果](ios26-mainline.md) · [v439 实机记录](evidence/k80-gpu-v439-cdc-scanout-summary-device-2026-11-20.json)

v400 用于更长的 1-TE 双缓冲试验，沿用 v399 的内核渲染路径、固件和根镜像。原生扫描会话上限为 12 秒或 1,536 次尝试，逐帧采样仍只覆盖起始 500 ms 或 32 次。 [v400 构建与输入](evidence/k80-gpu-v400-sustained-scanout-offline-2026-11-20.json)

v401 沿用 v400 的扫描写入和恢复路径，通过只读 `kern.zorn_screenprobe_window` 发布计划时间和 boot ID。K80 的 ScreenProbe v4 在前台等待计划，晚于计划 500 ms 才读到时不开始测量。应用日志记录计划，CDC 记录实际扫描会话，两者均以本次启动的 uptime 为基准。 [v401 精确构建](evidence/k80-gpu-v401-screen-probe-sync-offline-2026-11-20.json)

## 主机工作区

回收工具 `capture-data-overlay.py` 随完整快照保存 `header-and-bitmap.bin`。如旧快照缺这份元数据，设备仍在同一次回收的 Recovery 时，可以使用同一 `--scope`、`--metadata-for <snapshot.json>` 及新的 `--out` 目录只读补取。记录仅确认卷头和位图匹配，数据页沿用原快照的完整回读。转换后运行 `patches/storage/ios26-apfs-volume/check-retained-user-data.py --export <export.json> --out <新报告.json>`，比较两种文件系统的用户文件内容与链接目标。[已验证的输入和结果](evidence/k80-ios26-apfs-data-23g90.json)

检查系统进程是否读到上次留下的偏好时，在 `patches/storage/ios26-unixnu-ramblock/` 运行 `prepare-session-read.py --snapshot <上次回收的 snapshot.json> --initial-seed-record <初装种子记录> --out <witness.json>`，再用 `build-writable.py --session-read-witness <witness.json>` 加入同一次续启配方。先运行 `check-session-read.py` 检查错误摘要、短读和复制失败。设备回到 Recovery 后运行 `inspect-session-read.py <observation-resume 目录>`。它核对启动标识、镜像、续启页和串口，分别报告文件打开、完整长度读取与内容匹配。读取 UID 取自文件描述符，进程名独立记录。仅当有相应客户端证据时，才能判断偏好是否实际用于界面。[首次真机验证和输入](evidence/k80-ios26-apfs-data-23g90.json)

在共同父目录维护官方 `UniXNU/`、`UniXNU-zorn/`、`uefi-zorn/`（不依赖其他机型仓库），以及按需准备的 K80 小米内核与设备树参考。匹配候选记录中的 XNU、工具链、IPSW、依赖组件和原厂固件。Wi-Fi、摄像头等未验收组件的历史资料见对应阶段记录。

隔离 iOS 26 产物放在 `out/zorn/ios26-feasibility-20261107/`。复核新候选时查看同一轮的源码清单、实际编译配方、完整链接输入和 `boot-package/verified.json`。从新目录构建，保留已有归档及精确 SHA-256。准备工作区和证据中的本地输入路径均归属具体候选。 [主线验证记录](progress-2026-11-18-ios26-upstream-gpu.md)

## 格式 2 配置预检

在独立父目录准备 `UniXNU-zorn` 及同级官方 `UniXNU`，后者固定到 `39364ec9148c9d761b64ca0d9921b1d45ea25c18`。用 Python 3.11 或以上版本运行。

```sh
git -C UniXNU submodule update --init kits/XnuPrelink
bash UniXNU-zorn/scripts/check-package-profiles.sh "$PWD/out/profile-check"
```

脚本把 `profiles/os/ios-26.6.2-23G90/profile.toml` 安装到独立的上游检出，再用原版 `scripts/package.sh --check` 对两个明确的 profile 预检。23G90 解析为 iPhone18,1／v53ap、arm64e、16 KiB CPU 页和 `zorn_ios26_defconfig`。使用完整的 `--os ios-26.6.2-23G90`。上游数字别名 `--os 26` 解析为 iPadOS 26.5.2（23F84）。[官方打包流程](https://unixnu.com/zh/porting/packaging)

## 23G90 原生 release

首次验证转换后已安装的 Data 时，在 `prepare-writable-trial.py --resume` 的原 HFSX scope、模板证明和快照参数之外，提供 `--converted-store <转换后的 store.json>`，输出目录使用候选内核下的 `observation-converted`。工具核对转换来源、APFS 种子和完整逻辑卷，生成 `converted-expected.json`。真正启动前，Recovery 还会重读设备上的卷头、位图和全部已写页，并复核存储边界。该入口只核验已经安装的卷。首次启动后的回读可以克隆已核验的本地 APFS 镜像；第二次启动沿用普通同卷续启流程。[精确准备命令及回归证据](evidence/k80-ios26-apfs-data-23g90.json)

构建保留 Data 的 APFS 候选时，`build-data-init.py --retained-apfs` 生成板级 PID 1，`compose-data-root.py` 将其装入独立根镜像并校验启动文件。为该镜像重新生成只读页覆盖、哈希表和签名，再将 `--apfs-retained-seed-report`、相应的 `--seed` 和已验证的根镜像传给 `build-writable.py`。`--apfs-reader-release` 可指定同版 16 KiB 发布构建的 `native-inputs.json`。配方按卷 UUID 匹配种子，对照依赖和编译产物摘要，将七个受影响的对象纳入板级链接。仅在 APFS Data 候选中，VFS 配置表为原厂 APFS 留出注册项。[输入与配方](evidence/k80-ios26-apfs-data-23g90.json)

打包配方从已核验的只读 HFSX 根镜像读取并校验原版启动缓存、分离签名和板级 PID 1。用 `python3 -B patches/storage/ios26-apfs-volume/check-provider-package.py <候选内核目录>` 可重查链接对象、包内内核和看门狗参数。`check-store-barrier.py <候选内核目录>/source/ramblock` 从该次构建取出两个同步方法，与相同构建的位图写入实现一起做并发回归。主机在数据页和位图写入之间暂停写线程，分别检查全盘同步、范围屏障和位图写失败。旧构建 `ad435f8a` 复现提前返回，`05af3f55` 通过。真机可写 APFS 挂载和跨启动文件回读仍待对应原厂组件接入后验证。[离线包和回归结果](evidence/k80-ios26-apfs-data-23g90.json)

`patches/storage/ios26-apfs-volume/rehearse-store-transition.py` 用实际回收的 HFSX 镜像、对应的 33 块元数据、两个安装种子及 APFS 保留页记录，在临时克隆上演练首次切换和回滚。旧位图未标记的页，其底层内容未知，只要新位图需要该页就必须写入。用 `--undo-journal <新文件> --check-restarts` 保存原卷可见且将被覆盖的页、原位图和卷头，执行五处进程中断及恢复。日志含用户数据，保存在本机归档。每个阶段启动新的 RamBlock 读取进程，核对全卷摘要。实际参数和结果见[迁移演练记录](evidence/k80-ios26-apfs-data-23g90.json)。

验证用户文件跨启动保留时，给 `patches/storage/ios26-unixnu-ramblock/verify-data-persistence.py` 传入两次相邻启动的 `--first`、`--first-snapshot`、`--second`、`--second-snapshot` 和 `--witness mobile/Library/Preferences/com.apple.springboard.plist`。两次均须从已有 Data 继续启动。校验器对照两次启动前的页记录，再只读比较首次启动前及两次回收后的文件。首次启动需创建或改变文件，第二次回收后内容须一致。HFSX 需要回放日志时只读挂载已核验的独立回放副本。APFS 按卷 UUID 和所属磁盘匹配。已归档的两次 HFSX 启动可用于复测。[启动标识与回读结果](evidence/k80-ios26-apfs-data-23g90.json)

23G90 配方已修正内核 APFS 读取代码所报告的卷 UUID。`patches/storage/ios26-apfs-volume/check-volume-uuid.py` 对照原版与修正后的源码，核验同一容器中的两个卷。`prepare-retained-store.py` 用官方 RamBlock 从紧凑的初始种子和保留页重新读取完整 4 GiB Data，输出小型头部、位图及其引用的页数据路径。归档包含实际参数、原始输入及内核链接和打包摘要。[APFS 回归与发布核验](evidence/k80-ios26-apfs-data-23g90.json)

独立板级内核 `baa78013` 继承持久 Data 实测基线 `d123c2b1` 的配方，编入一份 APFS 种子。与 APFS 共享头文件有关的七个对象来自同版 16 KiB 完整重编，逐个核对了编译参数和依赖内容。该内核完整链接通过。其 PID 1 仍使用 HFS 挂载路径，当前归档止于离线内核。[板级内核和实际链接输入](evidence/k80-ios26-apfs-data-23g90.json)

在独立父目录准备 `UniXNU-zorn`、`uefi-zorn` 和固定提交 `39364ec9148c9d761b64ca0d9921b1d45ea25c18` 的 `UniXNU`。主机需要 Xcode 27.0（27A266a）、Python 3.11 以上、mtools、LLVM 的 `clang`、`llvm-objcopy`、`llvm-nm`。`inputs` 指向保留 `out/zorn/ios26-feasibility-20261107/` 和 `references/ios26-build-inputs-20261107/` 的本地输入树。

```sh
inputs=/path/to/pinned-23g90-inputs
bash UniXNU-zorn/scripts/prepare-ios26-release.sh --unixnu "$PWD/UniXNU"
UniXNU-zorn/scripts/package.sh --os ios-26.6.2-23G90 --no-deps \
  --release-inputs "$inputs" --uefi "$PWD/uefi-zorn" \
  --out "$PWD/out/zorn-release-23g90" --jobs 5
```

准备脚本已对齐官方 `UniXNU` `39364ec9148c9d761b64ca0d9921b1d45ea25c18`（可通过 `--unixnu <path>` 或 `UNIXNU_ROOT` 指定隔离检出），只在独立的上游检出应用板级构建钩子 `patches/unixnu-release/board-release-backend.patch`，`scripts/package.sh` 保持原样同步官方模板；历史 `ipados-17.7.11-21H461` 仍可在未打补丁的官方 `UniXNU` 上直接走标准流程。出于 DMCA 合规与纯 UniXNU 原则，历史非 UniXNU 对象（`hakios`/`redwood`）、闭源固件数组以及 58 MiB OS 根镜像 overlay 页刻意不进入 Git 仓库。通用 `release` 负责配置、步骤编排和最终 `verify`。23G90 的板级钩子从固定源码重建 XNU 和支持库，再编译板级对象，按记录顺序链接 arm64e 内核。生成的 `assym.s` 验证 CPU 页移位为 14。构建清单固定了已准备的 XNU 源码树、私有源文件和编译配方。[原生构建输入](../profiles/os/ios-26.6.2-23G90/native-release.json)

打包阶段新建 512 字节簇的 FAT32，写入新内核、固定加载器和 ADT，以流式 SHA-256 回读每个成员，再写入看门狗／触控交接标记并把 FAT 与固定 FD 封装为启动镜像。最终在 `zorn/ios-26.6.2-23G90/zorn_ios26/` 生成 `boot/boot.img`、`payload/payload.img`、`kernel/kernel.macho`、`package.manifest.json`。`kernel/native-inputs.json` 和 `payload/payload.json` 记录本次链接与封装输入。FD、加载器、ADT 和安装根采用精确的 v371 归档，本流程重建内核和载体。重试请选择新的输出目录。

独立暂存快照上的正式运行编译了 1194 个基础对象和 206 个板级对象，两个支持库均从源码重建。链接无未定义符号。通用校验通过后，另行回读了内嵌 FD、FAT、五个 FAT 文件和两个标记扇区。[本地 release 构建证据](evidence/k80-ios26-native-release-2026-11-19.json)

当前 23G90 配方将 provider 申领修补应用到固定的板级源码副本，并把新源码摘要及实际链接对象写入回执。独立检出重建了 1,400 个对象，保持 994 字节启动参数。通用 `verify` 及内嵌 FD、FAT 和五个成员回读通过。 [申领修复构建](evidence/k80-ios26-native-release-provider-2026-11-20.json)

23G90 的原生配方现在还会在固定 XNU 树的副本上应用两项官方联合目录修复。`native-release.json` 的 `kernel_patches` 固定补丁提交、原文件和结果摘要，`kernel/native-inputs.json` 记录本次应用结果。打包拒绝与本次源码清单不符的内核回执。此前归档仍对应修复前构建。[编译、链接与主机回归](evidence/k80-ios26-native-union-offline-2026-11-25.json)

## 固定输入的离线打包

准备原 v371 `boot-package` 归档、Python 3.11 以上、mtools 和 LLVM 的 `clang`、`llvm-objcopy`、`llvm-nm`。以下命令从归档重封装 FAT 和 boot，回读菜单与所有固定 FAT 成员，生成 `boot/boot.img`、`payload/payload.img`、`kernel/kernel.macho` 及 `package.manifest.json`，再运行 UniXNU 的标准产物校验。

```sh
verified=/path/to/v371/boot-package/verified.json
python3 -B UniXNU-zorn/scripts/package-ios26-v371-offline.py \
  --verified "$verified" --upstream UniXNU --uefi uefi-zorn \
  --out "$PWD/out/zorn/v371-budget-package"
```

整理版只移除旧菜单中的 `zorn26_gpu_provider_claim=1`。当前源码中实际读取的同类参数是 `zorn26_gpu_provider_claims_prep`。命令行由 1022 降至 994 字节，保留看门狗、Recovery 回收和触控选项。原 v371 归档和已安装根保持原身份。mtools 写入新 FAT 目录时间，因此每次重封装使用本次生成的 SHA-256。整理版的输出标记为离线验证，真机验收仍以原候选和对应审批记录为准。

当前构建验证通过上述本地命令执行。启动镜像和专有输入留在本机。

## 目录记录与日志

在共同父目录可离线检查格式 2 目录记录和查看 CDC 归档分析入口。

```sh
python3 UniXNU-zorn/scripts/check-catalog-record.py --upstream UniXNU
python3 UniXNU-zorn/scripts/analyze-ios26-ft-capture.py --help
python3 UniXNU-zorn/scripts/prepare-ios26-physical-review.py --help
```

v381 至 v399 可从保存的原始 `cdc.raw` 提取 DSI 逐帧早报。命令的 boot ID 和 `--te` 必须取自同一份精确构建清单。若同时保存了匹配的长版 `analysis.json`，用 `--full-analysis` 核对完成时间、采样像素变化和恢复状态。该命令读取串口归档。

```sh
python3 -B UniXNU-zorn/scripts/inspect_ios26_early_dsi381.py /path/to/cdc.raw \
  --boot-tag "$boot_tag" --te "$te"
```

v397 至 v399 的可选 `qa397` 字段记录已完成帧的请求和实际入队时间，并标记是否使用 DSI 期间开放的第二槽。传入同次启动的 `--full-analysis` 可核对帧 ID 和原请求时间。若需用旧版解码器回放，`--legacy-cdc` 会写出独立副本，移除这个短字段并保留其他字节。串口行空间不足时可能缺少该字段。 [入队时序与回归](evidence/k80-gpu-v397-swap-admission-timing-offline-2026-11-20.json)

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-admission-timing.py /path/to/cdc.raw \
  --boot-tag "$boot_tag" --te "$te" --full-analysis /path/to/analysis.json
```

同场景采集后，按 v398、v397 的顺序传入两份原始 CDC。回放比较前 250 ms 内的入队延迟、入队至 DSI 确认的延迟及端到端延迟。比较值要求两份记录覆盖完整时间窗、窗内已确认帧均有入队时间，且 v397 确实使用第二槽。可见帧率、场景一致性和 Recovery 返回由各自的观察记录确认。

```sh
pair=UniXNU-zorn/docs/evidence/k80-render-v398-v397-admission-comparison-2026-11-20.json
python3 -B UniXNU-zorn/scripts/compare-ios26-admission-timing.py \
  --pair "$pair" /path/to/v398/cdc.raw /path/to/v397/cdc.raw
```

v400 原始串口可用 `ls400` 回放整段会话，并与前缀 `ds381`、`qa397` 核对。传入同次运行的 ScreenProbe v3 回放报告可按 uptime 计算重叠时间。总 DSI 完成率用于定位传输开销，屏幕可见帧率仍以录像为准。新旧记录未能覆盖整段会话时，v400 会省略旧长包中的扫描区块，以免用部分帧推断最终缓冲状态。采样窗外的传输状态不明由 `ls400` 保留。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-sustained-scanout.py /path/to/v400/cdc.raw \
  --boot-tag "$boot_tag" --screen /path/to/k80-screenprobe-v3.json
```

回放 v408 时，从同次原始 CDC 读取 `st408`，核对其启动 ID 和同一行 `ls400` 的会话起点。报告包含是否请求启用暂存、实际缓冲容量、成功复制次数、复制字节和耗时，以及暂存和直读各自的 DSI 完成数与绘制耗时。需要继续使用 v400 分析器时，可通过 `--legacy-cdc` 导出移除了 `st408` 的副本并保留原始采集。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-stage408.py /path/to/v408/cdc.raw \
  --boot-tag "$boot_tag" --require-stage --legacy-cdc /path/to/v408/cdc-v400.raw
```

使用 v408（暂存开启）和 v409（暂存关闭）的完整原始 CDC 对照时，按以下顺序绑定启动 ID。回放要求两次 DSI 会话均完成并恢复扫描缓冲，且 v408 确有暂存帧完成。输出包含两个观察窗的 DSI 完成率与差值。同场景、屏幕实际帧率和返回 Recovery 由各次 ScreenProbe、录像与 Recovery 记录确认。

```sh
python3 -B UniXNU-zorn/scripts/compare-ios26-stage.py /path/to/v408/cdc.raw /path/to/v409/cdc.raw \
  --enabled-tag 9d68ba57ba654a21832fd4f515cb56f8 --disabled-tag 65b848ea05c547ce8618530715f0bc8d
```

回放 v439 和构建自它的 v440 时，使用各自的实机 CDC、启动 ID 和 `--te 2`。v439 开始优先发送 `ls400`、`st408` 和可用的 `lo431`。CDC 帧余量不足时，部分行会省略 `qa397`。

从 v441 的原始 CDC 读取同次 iOS 启动的 CPU 和 GPU 热点。计量单位为 0.1°C。有效传感器未覆盖对应组时，结果会标明该组不完整。Recovery 自身的温度用同次归档中的 TWRP 读回核对。 [v441 实机证据](evidence/k80-gpu-v441-tsens-probe-device-2026-11-20.json)

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-tsens441.py /path/to/cdc.raw --boot-tag "$boot_tag"
```

无人值守 GPU 候选在内核中每 250 ms 读取一次 TSENS，串口 `th441` 回传 CPU 和 GPU 各自的最高读数及有效传感器数量。GPU 启动需要完整的 19 路 CPU 和 8 路 GPU 样本。任一有效读数达到 80°C，或 GPU 任务调度后完整样本过期（有效期 1 秒），内核发起返回 Recovery，固件看门狗继续提供兜底。80°C 是本项目的试验停止阈值。v444 串口记录的峰值为 CPU 71.5°C、GPU 58.6°C，本次未触发温控中止。 [v444 实机证据](evidence/k80-gpu-v444-manual-ctl-device-2026-11-20.json) [温控策略与主机测试](evidence/k80-gpu-v442-tsens-guard-offline-2026-11-20.json)

v443 的 `ep443` 保存 EPSS 最高请求及硬件域读数，两者均按 kHz 回放。v444 的 `mc444` 记录一次原地址 `CTL_START`、DSI 确认及自刷新恢复。两条命令均需对应启动 ID 和原始 CDC。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-epss443.py /path/to/v443/cdc.raw --boot-tag "$v443_tag"
python3 -B UniXNU-zorn/scripts/inspect-ios26-manual-ctl444.py /path/to/v444/cdc.raw --boot-tag "$v444_tag"
```

对 v383 和 v384，直接用离线复核清单选择各自的 CDC 启动 ID 与 1-TE 配置。新版回放读取原始 `ds381` 早报和 `K80FT370` 长包，两者都收到时逐帧核对完成时间、RGB 采样变化和恢复状态。仅收到早报时，仍报告覆盖完整的 250 ms 内的 DSI 完成和 RGB 变化。长包完整且无终端 panic 时，还可读取实际走 GPU 路径的已完成帧的生产者及提交锁等待、DSI 编程到完成的分位数和样本数。

```sh
preflight=UniXNU-zorn/docs/evidence/k80-render-preflight-review-2026-11-20.json
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-capture.py \
  --preflight "$preflight" --version 383 /path/to/v383/cdc.raw
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-capture.py \
  --preflight "$preflight" --version 384 /path/to/v384/cdc.raw
```

同场景、Recovery 返回及完整新帧率需要对应的独立观察证据。离线回归使用 v366 既有时序构造新版串口封装，并检查 v370 的真实截断归档。 [回归入口](../scripts/check-ios26-render-capture.py)

v384／v385 局部图层对照使用独立复核清单。完整 CDC 长包里的 `full_scanout_session.seeded_layer_copies` 是整段观察窗的补拷计数。`fixed_250ms_phases.GPU_completed.CPU_copy` 是前 250 ms 内已完成 GPU 路径帧的 CPU 拷贝分位数。两份实录都应核对同一场景、部分图层是否出现，以及恢复结果。

```sh
preflight=UniXNU-zorn/docs/evidence/k80-render-v384-v385-comparison-2026-11-20.json
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-capture.py \
  --preflight "$preflight" --version 384 /path/to/v384/cdc.raw
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-capture.py \
  --preflight "$preflight" --version 385 /path/to/v385/cdc.raw
```

v385／v386 的刷新率对照使用 [60／120 Hz 固定输入](evidence/k80-render-v385-v386-comparison-2026-11-20.json)。将该文件用于同一回放命令，并分别选择 `--version 385` 和 `--version 386`。v386 的内核日志包含 `MiniIOMobileFramebuffer: software refresh 120 Hz` 标记。实际记录分别核对软件模式、合成器 VSync、DSI 完成和屏幕可见帧。两份内核的 1-TE 设置相同。

v386／v387 固定在同一 120 Hz 软件模式和 1-TE 节拍。用下面的命令分别回放同场景的串口记录。完整长包会把 `fixed_250ms_phases.GPU_completed.surface_cache_acquire` 单独列出。该字段只覆盖完成帧，现有格式没有区分显示写锁忙造成的重试次数。 [写锁改动对照及主机回放记录](evidence/k80-render-v386-v387-comparison-2026-11-20.json)

```sh
preflight=UniXNU-zorn/docs/evidence/k80-render-v386-v387-comparison-2026-11-20.json
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-capture.py \
  --preflight "$preflight" --version 386 /path/to/v386/cdc.raw
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-capture.py \
  --preflight "$preflight" --version 387 /path/to/v387/cdc.raw
```

v389／v390 对照复用相同固件、根镜像、120 Hz 软件模式和 1-TE 配置。回放可从早报或长包读出实际覆盖的时段。尝试计数达到 32 时，即使串口未置截断标记，也以最后一次确认换帧为覆盖终点。覆盖不足 250 ms 时不输出该比较窗的统计。 [精确对照与主机回放](evidence/k80-render-v389-v390-comparison-2026-11-20.json)

传入 ScreenProbe v3 的 JSON 报告可计算应用测量期与 DSI 短窗的 uptime 交集。两者从 `mach_absolute_time()` 换算时间。重叠时段仍需与同次启动的归档核对，整段 10 秒的屏幕帧率需要录像证据。 [Apple 时间基准](https://developer.apple.com/documentation/quartzcore/cacurrentmediatime())

```sh
pair=UniXNU-zorn/docs/evidence/k80-render-v389-v390-comparison-2026-11-20.json
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-window.py \
  --pair "$pair" --version 389 /path/to/v389/cdc.raw
python3 -B UniXNU-zorn/scripts/analyze-ios26-render-window.py \
  --pair "$pair" --version 390 --screen /path/to/screen-v3.json /path/to/v390/cdc.raw
```

v391／v392 用同一条命令回放两份归档。缓存同步、提交及生产者等待、CPU 拷贝和 DSI 完成的分位数差值仅在两边均有覆盖完整窗口的长包时输出。早报仍可报告对应窗口的 DSI 完成数。可分别传入 `--control-screen` 和 `--candidate-screen` 检查各自的 uptime 重叠。当前 DSI 短窗由 GPU 发布和桌面就绪触发，ScreenProbe 仍待部署，运行时需要另外核对同次启动、同一场景和回收记录。 [v391／v392 对照清单](evidence/k80-render-v391-v392-comparison-2026-11-20.json)

```sh
pair=UniXNU-zorn/docs/evidence/k80-render-v391-v392-comparison-2026-11-20.json
python3 -B UniXNU-zorn/scripts/compare-ios26-render-captures.py \
  --pair "$pair" /path/to/v391/cdc.raw /path/to/v392/cdc.raw
```

格式 2 元数据、旧兼容 profile 和实际 iOS 26 构建各自有固定输入。 [格式 2 记录](repository-format.md) · [历史 OS](archived-os.md)

## 同场景的屏幕观测

`ScreenProbe.app` 启动后自动绘制固定 960×960 画面。2 秒预热后测量 10 秒，测量期间三条扫描带显示相同的帧号和 CRC。应用使用系统 Metal 设备、公开的 CAMetalLayer 接口和 v193 留存的棋盘格着色器。arm64e 和 arm64 从同一份源码及着色器构建，写入同一构建 ID。 [v3 应用与验证清单](evidence/k80-metal-screen-probe-run-v3-offline-2026-11-20.json) · [v2 记录](evidence/k80-metal-screen-probe-window-v2-offline-2026-11-20.json)

v2 到第 12 秒停止测量提交。结束标记在两个 GPU 提交槽暂满时可在后续显示回调重试，提交成功后等待 Metal 的呈现回调。第 13 秒后停止发起新的 drawable 请求，第 14 秒截止接收标记呈现回调。日志分别报告标记未提交、已提交未收到呈现回调、已收到回调，以及测量命令的完成数。 [Apple 的 drawable 请求时限](https://developer.apple.com/documentation/quartzcore/cametallayer/allowsnextdrawabletimeout)

v3 沿用上述时序。预热时三条扫描带各编码运行编号的 10 位，应用三条日志记录带同一编号。录像需从预热开始录制。回放报告可识别编号缺失、冲突、出现在测量开始之后或与日志不符。

```sh
python3 -B UniXNU-zorn/patches/gpu/ios26-screen-probe-run-tag3/build-pair.py \
  --out /path/to/independent-probe-pair
```

视频回放取已保存的短片及画面内正向对齐的探针矩形。`X Y WIDTH HEIGHT` 使用视频原始像素坐标。工具记录实际视频时间戳、可见不同帧号、丢失或模糊标记以及扫描带之间的差异。扫描带差异也可能来自相机滚动快门。发布实际完整帧率时需要足够的实际相机采样和独立的整幅画面证据。

Sheng 的 i570 记录通过设备日志报告空闲时 130 fps。该记录缺少与 K80 共用的 Metal 场景及校准光学录像。K80 与 Sheng 的完整屏幕帧率仍需用相同场景采集。 [Sheng i570 记录](https://github.com/UniXNU/UniXNU-sheng/blob/1e0bbbd8496c81a89811c482fcbbc8b17abc4b87/porting.toml#L159-L163)

初版和 v2 的录像可用原回放工具读取。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-screen-probe.py /path/to/clip.mkv \
  --rect X Y WIDTH HEIGHT
```

v3 应用 stderr 和录像由随构建生成的工具回放。Sheng 侧用 `--role reference_arm64` 选择对应应用收据。

```sh
python3 -B /path/to/independent-probe-pair/video/inspect-run.py --role K80_arm64e \
  --log /path/to/ScreenProbe.stderr --rect X Y WIDTH HEIGHT /path/to/clip.mkv
```

K80 与 Sheng 可以直接比较两份 v3 录像和应用日志。每份录像从首个有效测量帧起等待 1 秒，再用原始视频 PTS 取固定 8 秒。扫描带全部一致且帧号前进才计入下界。帧号按顺序呈现时，由窗口外侧相邻的有效帧号限定上界。结果会报告三条扫描带的帧率区间、相机取样间隔、无法读取的样本及扫描带不一致的次数。区间重叠时无法据此判定快慢。 [配对回放证据](evidence/k80-sheng-screen-probe-comparison-offline-2026-11-20.json) · [FFprobe 帧记录](https://ffmpeg.org/ffprobe.html#Main-options)

```sh
python3 -B UniXNU-zorn/scripts/compare-ios26-screen-fps.py \
  --pair /path/to/independent-probe-pair/pair.json \
  --k80-log /path/to/k80.stderr --k80-video /path/to/k80.mkv --k80-rect X Y WIDTH HEIGHT \
  --sheng-log /path/to/sheng.stderr --sheng-video /path/to/sheng.mkv --sheng-rect X Y WIDTH HEIGHT
```

验收时须独立确认两段录像的采集时钟和各自的真机启动归属。优先保存原片与采集时钟记录。三条扫描带的结果只能覆盖对应区域，整屏帧率与撕裂仍需独立观察。

如果相机导出逐帧独立采集时间，可向双录像命令同时添加 `--k80-clock /path/to/k80-clock.json` 和 `--sheng-clock /path/to/sheng-clock.json`。每份 JSON 使用 `version: 1`、`clock: "independent_monotonic_ns"`、`video_sha256`、`video_pts_time_base: [分子, 分母]`、`timestamp_uncertainty_ns` 和 `frames`。按录像呈现顺序为每个样本提供一项 `[视频整数 PTS, 采集时钟纳秒]`。时间误差取整段归档中每个样本的保守上限，包含时钟漂移和同步误差。回放逐帧核对视频 PTS，按采集时间取 8 秒窗口，并在内外边界计入时间误差。采集时间的来源和误差依据需要与原片一起归档。

结果中的 `max_directly_confirmable_advances_per_s_from_camera_samples` 表示这段录像直接能确认的换帧数上限。归档 USB 相机片段的实际采样约为 30 帧每秒。 [采集时钟回放与历史相机归档](evidence/k80-sheng-optical-clock-offline-2026-11-20.json)

v401 的 K80 ScreenProbe v4 仍使用 v3 光学标记。两侧继续使用双录像对比命令，传入 v4 的 `pair.json`。K80 的应用日志加有 `ScreenProbeSync` 行，可用以下命令核对同一个 boot ID，并判断已恢复的 DSI 会话是否覆盖应用的整个 10 秒测量期。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-screen-probe-sync.py \
  --pair /path/to/v401-screen-probe/pair.json --boot-tag "$boot_tag" \
  --app-log /path/to/k80.stderr /path/to/k80/cdc.raw
```

v408 及更新候选使用下面的回放命令。先将同一次 K80 应用运行的双录像对比输出保存为 `k80-vs-sheng.json`，再传入本次原始 CDC 和同一份应用日志。命令同时核对 `st408`、`ls400`、启动 ID、运行编号、应用日志哈希和构建对哈希。仅检查 CDC 与应用窗口时可以省略 `--optical-report`。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-screen-probe-cdc.py \
  --pair /path/to/v401-screen-probe/pair.json --boot-tag "$boot_tag" \
  --app-log /path/to/k80.stderr --optical-report /path/to/k80-vs-sheng.json \
  /path/to/k80/cdc.raw
```

ScreenProbe v5 在应用日志增加 `ScreenProbePacing`。用 v5 的 `pair.json` 和同次 stderr 回放，可查看实际回调频率，以及提交槽忙、drawable 缺失、编码失败或超过截止点造成的跳帧。`drawable_total_us` 和 `drawable_max_us` 记录调用等待。K80 和 Sheng 的物理比较继续使用两侧各自的录像和相同应用日志。

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-screen-probe-pacing.py \
  --pair /path/to/pacing-v414/pair.json --role K80_arm64e /path/to/k80.stderr
```

ScreenProbe v6 沿用 v5 的节拍日志和回放命令，改用 v6 的 `pair.json` 和同次应用日志。v6 修复了编码跨过截止点后被丢弃的命令缓冲重复归还槽位的问题。 [v6 构建与 Apple M4 离屏回归](evidence/k80-screen-probe-slot-offline-2026-11-20.json)

ScreenProbe v7 在试验结束后为每个测量帧输出 `ScreenProbeFrame`，记录提交时间、Metal 命令完成回调时间和 drawable 报告的呈现时间。双录像回放用帧号连接相机样本与 Metal 记录，报告相同一组帧号在各自时钟上的间隔。K80 串口回放还会统计应用测量窗与 DSI 会话交集中的 Metal 事件。用独立相机时间标定来确认实际可见帧率。 [v7 构建、回放和 v418 离线预检](evidence/k80-sheng-screen-probe-frame-timing-offline-2026-11-20.json) · [Metal drawable 呈现时间](https://developer.apple.com/documentation/metal/mtldrawable/presentedtime)

```sh
python3 -B UniXNU-zorn/scripts/inspect-ios26-screen-probe-frames.py \
  --pair /path/to/frame-timing-v419/pair.json --role K80_arm64e /path/to/k80.stderr
```

两份 v7 包已在本机完成临时签名和完整性核对。两台设备上的应用安装、前台启动和真实帧率待测。应用运行编号可核对日志与录像。设备试验还须归档精确启动项、采集时间、串口与 Recovery 证据。 [本机签名回执](evidence/k80-metal-screen-probe-v419-local-signature-offline-2026-11-20.json)

v445 使用手动 `CTL_START` 并保留面板外部 TE。用 `--te 0` 回放 `ds381`，或用 `inspect-ios26-screen-probe-cdc.py --cadence 0` 核对同次应用日志、DSI 观察窗和原始串口。ScreenProbe 回放会同时校验 `th441` 与 `ep443`，并绑定剥离字段前的 CDC 哈希。主机用 v445 实机 CDC 配合合成应用日志验证回放。 [v445 离线构建](evidence/k80-gpu-v445-manual-live-offline-2026-11-20.json) [v445 串口与回放](evidence/k80-gpu-v445-manual-live-device-2026-11-20.json)

v446 的前台启动程序等待只读计划，随后只向系统请求启动已注册的 `/Applications/ScreenProbe.app`。应用把原有文本格式写入自己的临时目录，结束后刷新日志。精确副本的 `/System/Library/xpc/launchd.plist` 不存在，因此使用独立 LaunchDaemon。 [v446 流程与产物](evidence/k80-gpu-v446-screen-probe-foreground-offline-2026-11-20.json)

v447 启动包把差分页编入内核，启动仍从已装根读取。串口 `ro447` 的 1 表示 110 页原始内容检查完成，2 表示只读路径已返回替换页，3 表示拒绝。前置检查失败时中止根设备发布，挂载后遇到不匹配则停止后续根读取。真机串口确认了状态 2。视频覆盖约 230 秒，留存抽帧在扫描窗口附近可见锁屏。当前缺少应用启动状态和同次 Metal 计时，实际可见帧率待测。 [v447 构建与串口回归](evidence/k80-gpu-v447-screen-probe-ram-root-offline-2026-11-20.json) [v447 实机证据](evidence/k80-gpu-v447-screen-probe-ram-root-device-2026-11-20.json)

v448 的 `sp448` 依次记录启动器状态位、应用状态位和启动器报告结果加一，0 表示没有收到完整结果。状态位覆盖镜像激活开始、返回零或非零，以及计划未就绪、已交付或复制失败。实机出现 `3/0/0`。后续需核对完整签名检查、线程放行和实际退出状态，并区分显示所有者的就绪等待和计划发布。 [v448 串口回归](evidence/k80-gpu-v448-screen-probe-launch-offline-2026-11-20.json) [v448 实机记录](evidence/k80-gpu-v448-screen-probe-launch-device-2026-11-20.json)

## 设备验收

启动前核对精确内核、FD、加载器、ADT、菜单、固件、根和配置。当前目标为 `92988a43`／`zorn`／slot A。固定 runner 核验 Recovery、GPT、各保护范围和 BCB 整页及尾部，再以一轮 scope／ready／claim 执行。300 秒看门狗和 600 秒主机回收预算以对应清单为准。

v383 和 v384 使用相同 1-TE 配置。离线报告绑定实际启动包、GMU／CP／ZAP 输入和已安装历史根镜像。可用 `scripts/review-ios26-render-artifact.py` 重放构建输入核对，用 `scripts/inspect-zorn-gpt-archive.py` 重放已保存的主备 GPT 差异。报告保留设备停机状态。 [复核及所需输入](evidence/k80-render-preflight-review-2026-11-20.json)

v408、v409 和 v411 的持续扫描预检由下列工具从链接输入核对。它使用实际 12 秒窗口和 1,536 次尝试上限，保留 300 秒看门狗、600 秒主机回收上限和单次启动策略。`--root-proof` 使用对应只读根镜像的完整 SHA-256 回执。报告同时固定两份 ScreenProbe 应用的构建、可执行文件、着色器和配置。应用签名、安装、前台启动及沙盒读取仍需对应的真机证据。 [三份候选的离线预检](evidence/k80-render-sustained-preflight-2026-11-20.json)

```sh
python3 -B UniXNU-zorn/scripts/review-ios26-sustained-candidate.py \
  --candidate-evidence UniXNU-zorn/docs/evidence/k80-gpu-v411-iova-range-search-offline-2026-11-20.json \
  --historical-preflight UniXNU-zorn/docs/evidence/k80-render-preflight-review-2026-11-20.json \
  --root-proof /path/to/root-rehash.json --screen-probe-pair /path/to/sync-v401/pair.json
```

`scripts/audit-zorn-gpt-timeline.py` 扫描已保存的 K80 LUN 0 读回归档，校验主备表 CRC，并以主机文件时间定位最近一组匹配和首次差异。后续设备复核需在同一个授权 Recovery 会话中取得两份新 GPT 回读。若设备仍在停止状态，保留旧基线及原始归档。 [GPT 归档时间线](evidence/k80-gpt-hold-timeline-offline-2026-11-20.json)

恢复后核对原生日志启动 ID、串口完成状态和保护区回读。当前设备停止原因见主线状态及取证记录。 [存储保护](storage-unixnu64.md) · [当前验收边界](ios26-mainline.md)
