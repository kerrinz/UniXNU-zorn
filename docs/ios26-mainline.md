# K80 iOS 26 主线

目标是 Redmi K80（`zorn`、SM8650-AB、Adreno 750v2／Gen7.9.1）上的 iOS 26.6.2（23G90）。当前工作覆盖 direct-ring GPU、Metal、显示呈现和 FT3683。完成标准包括同一精确构建的固件和 GPU 任务、Metal 渲染与呈现、真实触控及客户端和资源生命周期。

## 当前实机基线 · v572

iOS 26.6.2（23G90），16 KiB arm64e，启动标识 `9f7345c51b69420f891fe99af13bf935`。在操作提示后，开机第 148.625260 至 701.468817 秒的 552 个连续窗口均读到 `0x80000002`，每个窗口有 60–61 次接口扫描。约一秒的相邻窗口最大间隙为 7 微秒。操作者报告流畅度基本保持开机水平；本轮没有测量屏幕可见 FPS。[实机证据](evidence/k80-gpu-v572-manual-end-device-2026-11-22.json)

v569 的 GPU 写回缓存一致性探针已完成离线编译、链接和受保护封装。其 CPU／GPU 双向可见性仍待该构建的实机证据。[离线构建](evidence/k80-gpu-v569-known-image-wb-offline-2026-11-22.json) · [封装记录](evidence/k80-gpu-v569-guarded-package-2026-11-22.json)

v570 的串口包未覆盖完整操作期。v571 增设专用包，记录了定时恢复前后的显示状态。v572 沿用 v568 的呈现路径和 v571 的串口协议，在单次人工结束构建中取消健康状态下的定时重启和定时慢扫。故障看门狗、过温保护、已预置的 Recovery 和存储边界继续生效。本次仅启动一次，主机在 740.96 秒时确认 TWRP，七处保护窗口逐字节一致。[v570](evidence/k80-gpu-v570-manual-cadence-device-2026-11-22.json) · [v571](evidence/k80-gpu-v571-dedicated-cadence-device-2026-11-22.json) · [v572 封装清单](evidence/k80-gpu-v572-guarded-package-2026-11-22.json)

使用保留的 v568 输入与本地私有构建树，从项目根目录重放 v572 离线构建；本命令不访问设备。公开仓库单独检出时仍需准备清单中的依赖。通用 release 的构建入口见[构建与调试](build-and-debug.md)。

```sh
python3 -B UniXNU-zorn/patches/gpu/ios26-two-te-completion-poll438/replay.py "$PWD" \
  --baseline UniXNU-zorn/docs/evidence/k80-gpu-v568-owner-fence-prefix-offline-2026-11-22.json \
  --patch UniXNU-zorn/patches/gpu/ios26-manual-end572/candidate.patch \
  --patch-target ZornUiSceneService269.cpp --label v572-manual-end
```

复核已归档的这一次运行时，把含 `cdc.raw`、`run.json` 和前后保护区样本的目录传给核验脚本。

```sh
python3 -B UniXNU-zorn/patches/gpu/ios26-manual-end572/verify.py "$TRIAL_DIR"
```

## 证据入口

- v366 的原生已知图像、fence 2 和 CPU 读回通过。锁屏 500 ms 内确认 15 次 DSI 换帧，另有 1 次在窗外完成。持续滑动帧率和撕裂待测。 [实机证据](evidence/k80-gpu-v366-early-scanout-cdc-device-2026-11-19.json)
- v368 的触控启动越过 APPs SMMU 发布检查，随后遇到 UFS 锁忙。v370 的 250 ms 有界取锁与空闲复查已上机，设备在 332.968 秒自动回到 TWRP。串口缺少包含实际 SMMU 结果的长包。 [v368 实机证据](evidence/k80-ft3683-v368-after-root-device-2026-11-19.json) · [v370 归档](evidence/k80-ft3683-v370-ufs-lock-incomplete-device-2026-11-19.json)
- v371 将 FT3683 SMMU 结果提前放入 CDC 进度包，完整内核、启动包和离线重放通过。v371 真机试验待排。 [精确构建清单](evidence/k80-ft3683-v371-early-smmu-cdc-offline-2026-11-19.json)
- v372 为 direct-ring `waitAll` 和 `waitRange` 各使用一次整体等待预算。前一个 fence 消耗预算后，后续 fence 只获得剩余时间。超时后仍只回收已由 CP 确认完成的作业。主机回归、完整链接和启动包校验通过。[离线证据](evidence/k80-gpu-v372-fence-drain-budget-offline-2026-11-19.json) · [Adreno740 等待源码](https://github.com/UniXNU/Adreno740/blob/1c9029bc3216a39d9e514ba41dee12e95e8f3598/NativeAdrenoSubmit.cpp#L969) · [Adreno830 fence 源码](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/A830Fence.cpp#L84)
- v373 在提交和缓冲区释放前的回收扫描中只读一次 CP 时间戳。主机测试覆盖三个在途作业的无进展、部分完成和全部完成。43 个 arm64e 对象重编、1,400 个对象完整链接、UniXNU `verify` 和启动包回读通过。实机帧率与延迟待测。[精确构建与回归证据](evidence/k80-gpu-v373-fence-sweep-offline-2026-11-19.json)
- v374 将 GPU 提交保护从 IOSurface 缓存维护延长到 CPU 及行拷贝线程读完像素。常规路径在等待 DSI 换帧前释放提交锁。显示写锁忙时保留队首帧并重新检查。主机并发回归、arm64e 完整链接、UniXNU `verify` 和启动包回读通过。屏幕撕裂与帧率待实机复测。 [精确构建与回归证据](evidence/k80-gpu-v374-presenter-source-lease-offline-2026-11-20.json)
- v375 恢复 v366 的 16.667 ms DSI 空闲等待上限，受试验剩余时间约束。双缓冲换帧在确认中断和写入缓冲地址前检查 DSI 命令 MDP 忙位。主机回归、arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v375-dsi-wire-idle-offline-2026-11-20.json)
- v376 将当前选中的 direct-ring 客户端接入既有的 1 秒关闭等待。当真实 fence 尚未完成时，保留该客户端的 GPU 上下文和资源，释放操作锁后继续观察。完成后沿原路径回收。关闭链、fence 和服务层主机回归、arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v376-selected-close-offline-2026-11-20.json)
- v378 将 GPU VM 的有效映射集中在表的前段。提交前缓存维护和完成后读回只遍历有效映射。3 个有效映射的主机对照从 4,096 个槽降到 3 个。稳定 handle、缓存维护、完成回收和故障保留通过回归。arm64e 完整链接、UniXNU `verify` 和启动包回读通过。实机渲染收益待测。 [精确构建与回归证据](evidence/k80-gpu-v378-packed-vm-offline-2026-11-20.json)
- v379 让同一次 CP 采样确认完成的作业共用一次导入缓冲区缓存读回。两笔作业的主机对照从两次降到一次。各作业的 fence 和引用仍逐个回收。六个提交器头文件使用者改用同一候选头文件并重编。arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v379-import-acquire-offline-2026-11-20.json)
- v380 在同一双缓冲路径上构建了 1-TE 候选和 2-TE 对照。切换和恢复节拍前均确认 DSI 命令 MDP 空闲、INTF 状态稳定。每帧仍需两路 VIG 地址一致和新 DSI 完成才能归还缓冲。两份构建均通过 16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读。对照核对了编译参数、源码、链接和启动输入，差异限于节拍编译选项及启动身份。 [精确构建与回归证据](evidence/k80-gpu-v380-live-one-te-offline-2026-11-20.json)
- v381 在两种节拍下均将逐帧 DSI 完成时间、采样像素变化、尝试上限和缓冲保留状态放入 CDC 早报。长版观察包缺失时，已收到的早报仍可计算有覆盖的 250 ms 窗口。主机用原生编码器回放 v366 的逐帧时间，确认早报与长版结果一致。两种节拍均完成 16 KiB arm64e 链接、UniXNU `verify` 和启动包回读。 [精确构建与回归证据](evidence/k80-gpu-v381-early-dsi-offline-2026-11-20.json)
- v382 让普通 GOP 与 1-TE 双缓冲路径共用原子领行，每批仍为 128 行。辅助线程领到首批才加入，完成写入屏障后离开。主机对照中，无辅助线程的 3,200 行绘制把呈现线程获取辅助锁的次数从 26 降到 2。并发覆盖和像素逐字节对照、16 KiB arm64e 完整链接、UniXNU `verify` 与启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v382-atomic-rows-offline-2026-11-20.json)
- v383 缓存 GOP 横纵采样坐标。主机用默认 1125×2436 画布和 1440×3200 面板验证，首次生成 4,640 个坐标，下一帧几何相同时全部复用。滤波、裁剪、并发绘制和行表不可用时的回退通过像素对照，完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v383-panel-sampling-offline-2026-11-20.json)
- v384 在软件 fence 回收或终止状态更新后唤醒等待中的呈现线程。线程醒来后在原有锁内重查就绪状态。无通知时仍以 1 ms 为重查预算，显示写锁冲突继续走原有重试。主机通过登记前后竞态、无进展超时和 IOSurface 生命周期回归。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v384-present-wake-offline-2026-11-20.json)
- v385 在 1-TE 双缓冲路径绘制首个局部图层前，仅从可见缓冲补拷图层未覆盖的像素。1440×3200 主机对照中，四周各留 1 像素时补拷量从 18,432,000 字节降至 37,104 字节，整帧输出逐字节一致。裁剪、奇数边界、并发绘制回归通过。重编 8 个 arm64e 对象后，1,400 个对象完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v385-partial-seed-offline-2026-11-20.json)
- v386 按 120 Hz 发布 K80 的软件显示模式，沿用原有 VSync 和普通 GOP 节拍逻辑。主机对照的定时周期由 16.67 ms 降到 8.33 ms，既有 `fb_hz` 覆盖和 1-TE 双缓冲逻辑保留。7 个对象重编后，1,400 个对象完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v386-software-refresh-offline-2026-11-20.json)
- v387 在 GPU fence 已就绪后先尝试取得显示写锁，再同步 IOSurface 缓存。主机对照中，写锁忙或已有待提交帧时，每次重试的缓存操作从两次降到零。写锁恢复后同一帧只提交一次，缓存同步出错时先释放显示写锁，再释放 GPU 锁。7 个对象重编后，1,400 个对象完成 16 KiB arm64e 链接，UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v387-writer-before-cache-offline-2026-11-20.json)
- v388 对双线性缩放先比较相邻源行的采样跨度，内容相同就跳过纵向混合和临时行写入。主机从 1125×2436 缩放到 1440×3200 的对照中，纯色从 5.98 降到 3.59 ms，块状画面从 6.49 降到 3.90 ms，渐变、噪声和右缘变化用例的差异在 1% 以内。像素逐字节一致，裁剪和并发回归通过。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v388-identical-filter-rows-offline-2026-11-20.json)
- v389 对已确认同色的起始列直接填充，任何会采到变化像素的列均按原权重滤波。以 v388 为主机对照，纯色从 3.58 降到 2.26 ms，小范围内部变化从 3.53 降到 2.43 ms，右缘变化从 5.96 降到 4.75 ms，渐变和噪声约慢 1% 至 1.5%。像素逐字节一致，采样边界、裁剪和并发回归通过。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v389-flat-prefix-offline-2026-11-20.json)
- v390 将每次缩放缓冲扩容从每个绘制线程各分配一次合并为一次分配。分配失败时当前图层按最近邻呈现，旧缓冲继续供容量足够的图层使用。单源行或纵向等高时继续用横向滤波，无需缩放临时缓冲。1 至 8 个绘制线程的失败注入、尺寸核对、裁剪及辅助线程汇合测试通过，16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v390-blend-scratch-offline-2026-11-20.json)
- v391 在双缓冲观测关闭时保留待呈现的队首帧，并在达到尝试上限后立即唤醒显示恢复流程。主机回归覆盖 GPU 缓存同步前后过期、绘制期间过期、最后一次传输拒绝，以及传输状态不明时保留资源。已通过 16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读。观测期内队首会保留至有界传输返回，提交方等待时间和实际屏幕帧率待实测。 [精确构建与回归证据](evidence/k80-gpu-v391-scanout-handoff-offline-2026-11-20.json)
- v392 按裁剪区域同步 IOSurface 源行。同一帧的多个图层如果引用同一对象，就同步一次合并后的行范围。录屏读取底层源面、默认裁剪和无效裁剪均按整面同步。主机用 2,436 行源面和 200 行裁剪范围对照，在 64 字节缓存行条件下记录到缓存操作数由 175,392 降至 14,400。映射边界、缓存属性拒绝、绘制和双缓冲交接回归通过。16 KiB arm64e 完整链接、全新 FAT 封装、UniXNU `verify` 和启动包回读通过。实机裁剪分布、锁占用和可见帧率待测。 [精确构建与回归证据](evidence/k80-gpu-v392-surface-cache-rows-offline-2026-11-20.json)
- v393 将横向同色前缀改为每次检查 8 个源像素，组内出现不同像素时逐个确定边界。以 v392 对照，在主机单线程从 1125×2436 缩放到 1440×3200 的测试中，纯色由 2.28 降到 1.61 ms，小范围变化由 2.40 降到 1.81 ms，右缘变化由 4.66 降到 4.09 ms。其余三种用例的差异在 1% 以内，所有像素逐字节一致。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v393-flat-block-scan-offline-2026-11-20.json)
- v394 在 GPU 绘制租约确认 ring 尾值已完成后发布该 fence。上一帧读像素期间，`SwapEnd` 可直接取这个值；下一帧仍在提交锁下核对最新尾值、完成状态和资源。主机并发回归覆盖更新尾值未完成、启动阶段、普通提交占锁和终止路径。16 KiB arm64e 完整链接、UniXNU `verify` 与启动包回读通过。双缓冲观测仍可能在 DSI 传输期间占住队首，实际入队耗时及屏幕帧率待测。 [精确构建与回归证据](evidence/k80-gpu-v394-present-fence-snapshot-offline-2026-11-20.json)
- v395 在外部显示写锁释放、恢复回调结束或写锁预约超时后唤醒呈现线程。唤醒后重新检查 GPU 和显示状态，1 ms 超时仍可触发复查。主机回归覆盖等待登记前后的竞争、DSI 到期保留队首，以及传输状态不明时保留资源。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。实际写锁竞争、唤醒延迟和屏幕帧率待测。 [精确构建与回归证据](evidence/k80-gpu-v395-display-writer-wake-offline-2026-11-20.json)
- v396 在 DSI 源地址已写入、flush 回读通过后，允许默认单槽路径使用已有的第二槽接收下一帧。当前帧仍留在队首直到 DSI 确认完成。编程前过期时沿用恢复后重试，编程后状态不明时停止呈现并保留缓冲和队列。两个受共享头文件影响的显示对象均重编，16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [精确构建与回归证据](evidence/k80-gpu-v396-dsi-queued-successor-offline-2026-11-20.json)
- v397 在完成 IOSurface 引用检查后记录实际入队时间，并标记本帧是否用了 DSI 期间开放的第二槽。CDC 的 `qa397` 短字段与同窗内已确认的 DSI 完成逐帧配对。主机验证覆盖序列化、时序拒绝和旧版回放。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。拒绝和超时帧的入队延迟需另外取证。 [精确构建与回归证据](evidence/k80-gpu-v397-swap-admission-timing-offline-2026-11-20.json)
- v398 是 v397 的同配置对照。默认单槽在当前帧退出队列后才接收下一帧，两版均记录 `qa397`，均使用 120 Hz 软件设置、1-TE 双缓冲及同一根镜像。主机测试覆盖第二槽、队首保留及配对回放。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。补齐同场景真机串口和光学记录后，可核对入队延迟、实际可见帧率和撕裂。 [v398 精确构建](evidence/k80-gpu-v398-swap-admission-control-offline-2026-11-20.json) · [配对证据](evidence/k80-render-v398-v397-admission-comparison-2026-11-20.json)
- v399 基于 v397，直接填充两条源行共有的同色前缀，剩余像素继续执行原有两阶段双线性滤波。1125×2436 缩放至 1440×3200 的单线程主机对照中，右缘变化用例的中位数从 4.061 降到 1.563 ms，其余五个合成用例慢约 0.06% 至 1.47%。六类画面逐字节一致，300 个裁剪及取样边界用例、DSI 队列和 CDC 回归通过。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。真机收益取决于实际画面的覆盖程度。 [v399 精确构建与测试结果](evidence/k80-gpu-v399-shared-flat-prefix-offline-2026-11-20.json)
- v400 基于 v399，将实际 1-TE 双缓冲试验延长至 12 秒，最多 1,536 次传输尝试。500 ms／32 次仍是逐帧采样上限。新 CDC 字段 `ls400` 汇总整个会话的 DSI 完成、拒绝和恢复状态。主机回归覆盖越过采样上限、传输状态不明时保留资源，以及与 ScreenProbe 测量期对齐。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。试验仍由 GPU 发布和桌面就绪触发，能否覆盖实际应用测量窗待真机确认。 [v400 精确构建与回归](evidence/k80-gpu-v400-sustained-scanout-offline-2026-11-20.json)
- v401 在 GPU 和桌面就绪后提前 1.5 秒发布一次只读扫描计划。已在前台的 K80 ScreenProbe v4 从计划时间开始计预热和测量，并把相同的 boot ID 写入应用日志。CDC 回放再核对实际 DSI 会话是否覆盖完整的 10 秒测量期。Sheng 侧从同一套源码构建，场景、着色器和测量窗口相同。内核链接、两种应用 ABI 链接、UniXNU `verify`、启动包回读及主机时序回归均通过。前台启动和实际 iOS 沙盒读取权限仍待真机验证。 [v401 精确构建与回归](evidence/k80-gpu-v401-screen-probe-sync-offline-2026-11-20.json)
- v403 从已在内核内存中的 IB 命令生成提交诊断，减少从写合并命令环读回的次数，并合并一次板级提交的两次全系统屏障。主机对照覆盖 24,576 组提交，包和诊断记录逐字一致，命令环诊断读取由 5,996,544 次降至 1,245,184 次。回绕、发布失败、WPTR 和 fence 回归通过。9 个对象重编后以 1,400 个对象完成 16 KiB arm64e 链接，UniXNU `verify` 和启动包回读通过。v402 的缩小发布范围实验已归档，实际写合并后端会跳过该缓存维护。设备仍受 GPT 停止标记保护，实机帧率待测。 [v403 精确构建与回归](evidence/k80-gpu-v403-ring-submit-overhead-offline-2026-11-20.json)
- v404 复用已在客户端使用的 Houji 句柄索引，用于 GPU VM 的提交校验和 fence 回收。满载 4,096 项映射时，全部句柄查找从 8,398,848 次映射槽访问降到 6,419 次索引探测。删除、换位、槽位复用和失败保留通过主机回归。索引为每个 VM 增加 128 KiB 固定元数据。受影响的 14 个对象重编，1,400 个对象完成 16 KiB arm64e 链接，UniXNU `verify` 和启动包回读通过。实机提交耗时和可见帧率待测。 [v404 精确构建与回归](evidence/k80-gpu-v404-vm-handle-index-offline-2026-11-20.json)
- v405 在同一行绘制线程内核对所有横向采样所用的源像素，源行完全一致时复用已滤波的输出行。1125×2436 到 1440×3200 的主机对照中，块状画面中位数由 3.90 降至 1.65 ms，小范围变化用例由 1.82 降至 1.16 ms，其余四类在 1% 内。六类画面逐像素一致，256 组并发裁剪以及 DSI 队列回归通过。每个绘制线程额外申请一行暂存，申请失败时沿用原路径。16 KiB arm64e 链接、UniXNU `verify` 和启动包回读通过。实机拷贝时间和屏幕帧率待测。 [v405 精确构建与回归](evidence/k80-gpu-v405-filtered-row-reuse-offline-2026-11-20.json)
- v406 在 1-TE 路径确认 DPU 锁存、撕裂事件和写行前进后，将 DSI 完成查询间隔由 1 ms 缩到 500 µs。1,000 个模拟相位中，轮询造成的平均观测延迟由 499.5 降至 249.5 µs。原有完成判据、100 ms 超时和不确定时保留缓冲的规则继续生效。队列及持续扫描 CDC 回归、16 KiB arm64e 链接、UniXNU `verify` 和启动包回读通过。真机唤醒开销、传输延迟及可见帧率待测。 [v406 精确构建与回归](evidence/k80-gpu-v406-dsi-completion-cadence-offline-2026-11-20.json)
- v407 在有界双缓冲呈现中，将符合条件的单层全屏 IOSurface 复制到 12 MiB 的 CPU 私有暂存，再释放 GPU 提交锁。CPU 缩放继续持有显示写锁，同时下一次 GPU 提交可以进行。主机对照中的锁内时间从 6.56 降到 0.22 ms，总 CPU 时间从 6.56 升到 6.79 ms。原源面在释放后被并发改写的用例仍逐像素一致。越界、录制和不符合条件的帧沿用原路径。16 KiB arm64e 链接、UniXNU `verify`、启动包回读及 DSI 回归通过。实机并行收益待测。 [v407 精确构建与回归](evidence/k80-gpu-v407-scaled-source-staging-offline-2026-11-20.json)
- v408 在同一段 DSI 会话内记录暂存次数、复制耗时，以及暂存和直读各自的完成帧数与绘制耗时。串口回放用启动 ID 和 `ls400` 的会话起点校验 `st408`。当前候选默认启用暂存，`fb_stage_scaled=0` 可用于单独构建对照。16 KiB arm64e 链接、UniXNU `verify`、启动包回读和串口回放通过。实机帧率待测。 [v408 精确构建与回归](evidence/k80-gpu-v408-staging-cdc-offline-2026-11-20.json)
- v409 是 v408 的关闭暂存对照，两包使用独立启动 ID。GPU、面板、1-TE、启动参数、FD 和根镜像输入一致。源差异检查确认只有暂存默认值和启动标识改变，1,392 个保留链接对象的哈希一致。对照回放校验启动 ID、暂存状态和完整的 DSI 观察窗。实机同场景对照与 Sheng 光学帧率比较待测。 [v409 对照构建与回归](evidence/k80-gpu-v409-staging-control-offline-2026-11-20.json)
- v410 在每次提交的 IB 快照和周期缓存审计中复用 VM 句柄索引。满载 4,096 个映射的快照回归由 8,390,656 次槽访问降至 6,419 次哈希探测。新旧路径的快照、跨页审计、失败返回和回调顺序一致。14 个受影响对象重编，16 KiB arm64e 完整链接、UniXNU `verify` 与启动包回读通过。实机提交延迟和帧率待测。 [v410 精确构建与回归](evidence/k80-gpu-v410-ib-mapping-lookup-offline-2026-11-20.json)
- v411 对 GPU VM 的低、高地址区分别做二分查找，用于映射重叠检查、插入和解绑定位。26.6.2 主机回归覆盖 32,768 次随机变更、相邻区间以及高地址上界；262,144 个区间的模型中，256 次空隙查询从 67,108,864 次槽访问降至 4,352 次二分探测。14 个受影响对象重编，UniXNU `verify` 和启动包回读通过。实际 `BoMap` 延迟和屏幕帧率待测。 [v411 精确构建与回归](evidence/k80-gpu-v411-iova-range-search-offline-2026-11-20.json)
- v412 随映射成功、解绑成功和种子导入维护各缓存属性类别的区间计数。GPU VM 预检通过计数选择物理别名核对路径，避免每次都遍历整表统计。32,768 组随机回归覆盖允许、冲突、索引与逐对核对。14 个对象重编，16 KiB arm64e 完整链接、UniXNU `verify`、启动包回读及既有提交回滚回归通过。实机 `BoMap` 和屏幕帧率待测。 [v412 精确构建与回归](evidence/k80-gpu-v412-alias-class-count-offline-2026-11-20.json)
- v413 在 GPU VM 的映射发布、解绑和槽位移动时维护可写导入位图。真实 fence 完成后，缓存回读和 IOSurface 通知依原顺序遍历这些槽位。4,096 个映射、5 个可写导入的主机对照中，两遍由 8,192 次槽访问降至 134 次位图读取。8,192 次生命周期变更和 11 组实际退休链回归通过，16 KiB arm64e 完整链接、UniXNU `verify` 与启动包回读通过。实机呈现延迟待测。 [v413 精确构建与回归](evidence/k80-gpu-v413-writable-import-index-offline-2026-11-20.json)
- v416 优化 1125×2436 到 1440×3200 双线性缩放的纵向混合。对齐行在 64 位整数中同时混合两个像素，奇数起点、尾部及未对齐地址走标量。与 v413 采用相同行复用策略的主机对照中，渐变 6.47→5.32 ms，噪声 6.61→5.43 ms，六类图像逐像素一致。16 KiB arm64e 完整链接、UniXNU `verify`、启动包回读和暂存所有权回归通过。 [v416 精确构建与回归](evidence/k80-gpu-v416-vertical-pixel-pairs-offline-2026-11-20.json)
- v417 缩放时以自然对齐的 64 位写入填充单行纯色前缀，裁剪产生的未对齐起点和单像素尾部使用 32 位写入。与 v416 的主机对照中，纯色帧 1.65→1.08 ms，其余五类场景的中位数差异在 1.2% 内，输出逐像素一致。原生链接、UniXNU `verify`、启动包回读与持续采样的离线预检通过。 [v417 构建与主机回归](evidence/k80-gpu-v417-flat-span-stores-offline-2026-11-20.json)
- v418 为一次 direct-ring 提交复用同一 PM4 IB 包头，以 256 位局部位图跳过可证为新句柄的线性查找。碰撞时仍比较完整句柄。128 个连续句柄的主机用例中，128 次编码降到 1 次，8,128 次句柄比较降到零，命令准备从 3.80 降到 0.22 µs。4,096 组批次的命令字和引用顺序一致，失败回滚、资源回收、16 KiB arm64e 原生链接、UniXNU `verify` 与启动包回读通过。 [v418 构建与主机回归](evidence/k80-gpu-v418-ib-batch-setup-offline-2026-11-20.json)
- ScreenProbe v7 为 K80 和 Sheng 的同一场景记录逐帧 Metal 提交、命令完成回调与 drawable 呈现时间。配对录像可按可见帧号核对 Metal 记录，K80 CDC 可核对同一测量窗内的 DSI 会话。两种架构已链接，Mac 离屏测试和合成回放通过。 [v7 测量工具与 v418 离线预检](evidence/k80-sheng-screen-probe-frame-timing-offline-2026-11-20.json)
- v420 在有界双缓冲会话中将裁剪和多图层的 IOSurface 源行复制到现有 12 MiB 暂存。同一源面的多个图层共用覆盖所需行的副本，全部输入检查通过且装得下才提前释放 GPU 提交锁。三层裁剪的主机模型复制 955,404 字节，锁内时间从 1.51 降至 0.015 ms，输出逐像素一致。16 KiB arm64e 链接、启动包回读、CDC 和 ScreenProbe v7 离线预检通过。 [v420 构建与主机回归](evidence/k80-gpu-v420-layered-stage-offline-2026-11-20.json)
- v421 对同一 IOSurface 的裁剪行按区间处理，相邻或重叠区间合并，分离区间分别同步缓存和暂存。主机三层对照中，快照由 9,249,804 降至 1,033,740 字节，复制中位数由 297 降至 28 µs。缓存模型的维护行数由 144,288 降至 5,112，所有实际使用区间的属性检查通过后才维护缓存。像素、容量和并发回归、16 KiB arm64e 链接、启动包回读和 ScreenProbe v7 离线预检通过。 [v421 构建与主机回归](evidence/k80-gpu-v421-disjoint-rows-offline-2026-11-20.json)
- v423 在同一 IOSurface 的多个裁剪区间之间共享 CPU 页属性检查，并在所有区间处理完成后执行一次屏障。主机模型中，两处远隔的裁剪区间从 88 次页属性查询降到 44 次，缓存维护地址逐项一致。不同裁剪落在同一缓存行时只维护一次。后段 Device 属性拒绝、原生链接、启动包回读及 ScreenProbe v7 离线预检通过。 [v423 构建与主机回归](evidence/k80-gpu-v423-cache-batch-offline-2026-11-20.json)
- v424 将 12 MiB CPU 暂存交给呈现线程，普通 GOP 与有界 DSI 会话使用同一缓冲。支持的帧在源面复制后释放 GPU 提交锁。录制、分配失败和不符合暂存条件的帧使用原路径。1125×2436 到 1440×3200 的普通 GOP 主机对照中，锁占用中位数由 5.32 降至 0.214 ms，像素一致。原生链接、UniXNU `verify`、DSI/CDC 回归与 ScreenProbe v7 离线预检均通过。 [v424 构建与主机回归](evidence/k80-gpu-v424-presenter-stage-offline-2026-11-20.json)
- v425 在 GPU 提交锁忙时让呈现线程先释放注册锁，并在提交方解锁时唤醒。fence 仍在提交锁保护下读取。主机并发回归覆盖锁竞争、解锁与重新检查交错、fence 退休及失败路径。受影响的 16 KiB arm64e 对象已重编，完整链接和实机帧率待验证。 [v425 原生对象与主机回归](evidence/k80-gpu-v425-presenter-issuer-object-offline-2026-11-20.json)
- 23G90 本地 `release` 已从固定源码重新编译 16 KiB arm64e 内核并生成 K80 启动包。通用 `verify` 和载体回读通过。该产物尚待实机验证。[本地 release 记录](evidence/k80-ios26-native-release-2026-11-19.json)
- 最近的 v366 人工验收在启动前发现主 GPT 的 `vm-bootsys_b` 属性位与保护基线不一致。启动次数为零，手机当时在 TWRP，设备停止标记保持有效。 [启动前取证](evidence/k80-v366-manual-preboot-stop-2026-11-19.json)
- v383 和 v384 的离线验收输入已逐项复核。两份候选的 FD、加载器、ADT、FAT 菜单和 32 GiB 根镜像一致，根镜像已完整重算 SHA-256。历史 v370 恢复后的主备 GPT 均与保护基线逐字节一致。v366 停机当次只有主 GPT，差异集中在 `vm-bootsys_b` 的第 55 位及 CRC。Qualcomm 的公开工具将第 55 位描述为 A/B `unbootable`，K80 固件对此项的处理和变化来源仍待核实。 [离线复核证据](evidence/k80-render-preflight-review-2026-11-20.json) · [Qualcomm GPT 属性定义](https://github.com/qualcomm-linux/qcom-ptool/blob/main/qcom_ptool/schema/partitions.schema.json#L102-L105)
- LUN 0 归档复核找到 1,152 组与基线逐字节相同的相邻主备读回。按主机归档时间，2026-11-19 13:13:28 的 v370 Recovery 回收是最后一组匹配记录，22:15:23 的 v366 预检是唯一的同布局差异。两处均记录为 slot A 的 TWRP。公开 Qualcomm HAL 在设置该属性时会更新两份 GPT，v366 当次只有主表，写入来源仍无法确定。 [归档时间线](evidence/k80-gpt-hold-timeline-offline-2026-11-20.json) · [Qualcomm 参考 HAL](https://android.googlesource.com/platform/hardware/qcom/bootctrl/+/34d16f4673fed483b77373efa5b126448d2c9df3/boot_control.cpp#208)
- 机主报告线刷保留了 `userdata`。随后从同一 slot A TWRP 会话只读取得主备 GPT。两份表的 CRC 均有效，分区记录相同。与旧基线相比，两份表均只改动 `vm-bootsys_b` 第 55 位及 CRC，`userdata` 和 `unixnu` 的分区记录一致。本轮仅覆盖 GPT 元数据，启动保护仍有效。 [线刷后回读](evidence/k80-gpt-recovery-readback-2026-11-20.json)
- 机主批准 v424 单次临时启动。摄像头拍到 iOS 锁屏，机主看到桌面缺少液态玻璃。334.35 秒后自动回到 slot A TWRP，主备 GPT、根与 Data 保护窗口的读回一致。CDC 未枚举，持久化页仍保留 v370 的启动 ID，本轮 GPU 合成、扫描输出帧率和 Metal 待验证。 [v424 实机记录](evidence/k80-gpu-v424-lockscreen-recovery-device-2026-11-20.json)
- v424 链入的原生日志写入器使用旧 GPT 摘要。用实机回读重放可复现主表拒绝和零写入。持久化校验通过且 CDC 完成三帧后，当前启动路径才会调度 GPU。v426 在该独立构建中绑定已核对的主备表摘要。原生写入器回归验证匹配表只写并读回原有一页，混搭或损坏的表拒绝写入。16 KiB arm64e 完整链接、UniXNU `verify`、启动包回读和持续扫描离线预检通过。串口恢复、GPU 和液态玻璃仍需真机验证。 [v426 构建与回归](evidence/k80-gpu-v426-record-gpt-offline-2026-11-20.json)
- v426 单次试验的启动包、主备 GPT 和保护窗口已独立归档。入口在没有本轮授权时拒绝发出第一条设备命令。回收后的解析已用历史 GPU fence、实际 Recovery 归档和合成 CDC 检查，覆盖旧启动 ID、坏 CRC 和截断数据。试验先核对本次 4 KiB 日志页和前三帧 CDC，再查同次 GPU fence、已知图像与 DSI 记录。 [v426 试验准备](evidence/k80-gpu-v426-observation-prepared-2026-11-20.json)
- v426 从现有只读 iOS 根启动，持久化页更新为本次启动 ID，收到 30 帧 CDC。GPU 工作线程在第 3 帧进入已调度状态，第 14 帧进入失败状态，全程未报告 GMU 所有者发布或已知图像 fence。334.45 秒后自动回到 slot A TWRP，主备 GPT、已安装 iOS 根及 Data 保护窗口复核通过。机主确认线刷本身不作为执行限制，旧 GPT 停止标记已归档清除。 [v426 实机日志与回收](evidence/k80-gpu-v426-cdc-restored-device-2026-11-20.json)
- v427 的原生日志写入器先校验各自有效的 GPT 头和条目 CRC，再核对 `unixnu` 的身份、范围和重叠情况。其他分区条目变化不会阻止原有 4 KiB 日志写入。主机侧同时核对 Recovery 使用的 `misc` 和两个实际设备节点，可归档本次读取作为固定 runner 的新输入。18 组主机回归、16 KiB arm64e 链接、UniXNU `verify`、启动包回读和离线预检通过。v427 待实机，v426 的 GMU 所有者发布问题继续排查。 [v427 构建与回归](evidence/k80-gpu-v427-protected-gpt-offline-2026-11-20.json) · [UEFI GPT 规范](https://uefi.org/specs/UEFI/2.10/05_GUID_Partition_Table_Format.html)
- v428 在 30 帧串口中确认板级准备返回 phase 3，CommandDB 线程提交成功，等待 GMU 所有者 30 秒后超时。新版 GPT 校验已在实机生成本次启动 ID 的持久化页。334.06 秒后自动回到 slot A TWRP，7 组保护窗口前后一致。 [v428 实机记录](evidence/k80-gpu-v428-gmu-startup-status-device-2026-11-20.json)
- 精确链接的板级驱动仍消费 `zorn26_gpu_provider_claim=1`，但 v371 打包为了把命令行从 1022 缩减到 994 字节删掉了它。后续 CommandDB 工作线程要求实际持有两个 provider，缺少申领会在 guarded mappings 前返回。v429 让显式启用的 guarded-maps 路径请求原有申领，显式 claim 参数仍可覆盖，所有板级前置检查继续生效。13 项主机用例、独立检出的 16 KiB arm64e 通用 release、`verify` 和启动包回读通过。 [候选补丁与回归](evidence/k80-gpu-v429-guarded-map-provider-offline-2026-11-20.json) · [通用 release](evidence/k80-ios26-native-release-provider-2026-11-20.json)
- v429 实机恢复 GMU 所有者发布，六个检查点应答完成。原生已知图像任务的 fence 2 与 CPU RGBA 读回通过，提交、设备引用和表租约检查均通过。1-TE 会话完成 4 次 DSI 换帧和 5 次安全拒绝，在第 10 次尝试失去完成观测后保留资源。334.77 秒后自动回到 TWRP。 [v429 实机记录](evidence/k80-gpu-v429-guarded-map-provider-device-2026-11-20.json)
- v430 将同一套驱动改成 2-TE 对照。板级 provider 修复、菜单、固件和存储输入与 v429 一致。GPU 已知图像和 fence 2 再次通过。DSI 会话在 2.40 秒内确认 79 次完成，第 80 次在确认编程结果时停在不确定状态并保留资源。342.70 秒后自动回到 TWRP，保护窗口一致。该窗口没有达到持续实测要求。 [v430 实机记录](evidence/k80-gpu-v430-two-te-control-device-2026-11-20.json) · [对照构建](evidence/k80-gpu-v430-two-te-control-offline-2026-11-20.json)
- v431 保留 1-TE 的现有检查和失败处置，将 DSI 终止原因及最后一次只读观测随同会话写入 CDC。主机分别覆盖写入失败、未锁存、丢失租约和超长采样间隔，并用两次实机前缀回放错会话、错误尝试号和重复字段。原生链接、UniXNU `verify` 和启动包回读通过。 [v431 构建与回归](evidence/k80-gpu-v431-dsi-observation-loss-offline-2026-11-20.json)
- v431 单次临时启动后 90.13 秒自动回到 TWRP，7 组保护窗口一致。持久化页沿用前一启动，CDC 未枚举，Recovery 的 pstore、last_kmsg 与启动原因字段均未提供本次记录。无法判定提前返回的具体阶段，DSI 终止分支仍待验证。 [v431 回收记录](evidence/k80-gpu-v431-early-recovery-device-2026-11-20.json)
- v432 在 2-TE 路径确认 182 次 DSI 完成和 2 次写入前拒绝，持续 5.42 秒。第 185 次传输在 CTL FLUSH 仍待处理时读到新的 tear 事件，写入后状态不明，两个缓冲被保留。相机拍到 iOS 锁屏，334.71 秒后自动回到 TWRP，7 组保护窗口一致。 [v432 实机记录](evidence/k80-gpu-v432-two-te-observation-device-2026-11-20.json) · [候选输入](evidence/k80-gpu-v432-two-te-observation-offline-2026-11-20.json)
- v433 读取 K80 已核验的 TE 帧计数，在 VIG/CTL 写入前复查 TE 边沿、DSI 事件和待处理 FLUSH。前后采样超过 250 微秒也会写入前让出。原有写入后失败和资源保留逻辑继续生效。主机回归覆盖计数回绕、新 IRQ、采样超时和读取失败。16 KiB arm64e 原生链接、UniXNU `verify` 和启动包回读通过。 [v433 构建与回归](evidence/k80-gpu-v433-te-arm-guard-offline-2026-11-20.json) · [小米显示驱动源码](https://github.com/MiCode/vendor_opensource_display-drivers/blob/3f527f3e55ef27f240507ace3181d13900c3ed7f/msm/sde/sde_hw_intf.c)
- v433 实机再次通过已知图像和 fence 2。显示完成 34 次，第 38 次在 FLUSH 待处理时再次读到新 tear 事件，资源按原条件保留。334.94 秒后自动回到 TWRP。 [v433 实机记录](evidence/k80-gpu-v433-te-arm-guard-device-2026-11-20.json)
- v434 在进入显示会话前只读观察两次相邻 TE 回绕，采用两次观测中较短行跨度的前半段作为写入窗口。无法校准时退出本次显示试验。主机回归覆盖计数回绕、跳边沿、停滞、超时和晚相位下零源地址写入。原生链接、UniXNU `verify` 和启动包回读通过。 [v434 构建与回归](evidence/k80-gpu-v434-observed-te-window-offline-2026-11-20.json)
- v434 实机跑完 12 秒 2-TE 会话，146 次 DSI 完成、184 次写入前拒绝，恢复原扫描配置，334.85 秒后自动回到 TWRP。 [v434 实机记录](evidence/k80-gpu-v434-observed-te-window-device-2026-11-20.json)
- v435 对写入前晚相位拒绝最多等 12 毫秒，在可用相位检测到线路空闲后，用已经绘制的缓冲重新检查并提交一次。同样 12 秒内完成 234 次、拒绝 30 次，恢复原扫描配置并归还扫描缓冲。DSI 完成速率由 12.17 增至 19.48 次每秒。334.95 秒后自动回到 TWRP，7 组保护窗口一致。 [v435 实机记录](evidence/k80-gpu-v435-te-window-rearm-device-2026-11-20.json) · [源码与回归](evidence/k80-gpu-v435-te-window-rearm-offline-2026-11-20.json)
- v436 仅将场景节拍从 2-TE 改为 1-TE。实机再次通过已知图像和 fence，显示先发生 46 次写入前拒绝，第 47 次在 FLUSH 待处理时读到新 tear 事件，全程无确认的 DSI 完成。扫描缓冲保留至 334.88 秒后自动回到 TWRP，7 组保护窗口一致。 [v436 实机记录](evidence/k80-gpu-v436-one-te-control-device-2026-11-20.json) · [对照构建](evidence/k80-gpu-v436-one-te-control-offline-2026-11-20.json)
- v437 保留 2-TE 和一次只读重试，使用两个实测周期中较短跨度的前三分之二作为写入窗口，保持最后三分之一的余量。实机在 12.013 秒内确认 255 次 DSI 完成、9 次写入前拒绝，完成率 21.23 次每秒，原扫描配置成功恢复。已知图像与 fence 再次通过，342.99 秒后自动回到 TWRP，7 组保护窗口一致。 [v437 实机记录](evidence/k80-gpu-v437-te-window-reserve-device-2026-11-20.json) · [源码与回归](evidence/k80-gpu-v437-te-window-reserve-offline-2026-11-20.json)
- v438 将已确认锁存和 kickoff 后的 DSI 查询间隔从 1 ms 缩至 500 µs。实机确认 253 次完成和 12 次写入前拒绝，12 秒完成率为 21.08 次每秒。原扫描配置成功恢复，345.08 秒后自动回到 TWRP，7 组保护窗口一致。继续使用 v437 作为 2-TE 基线。 [v438 实机记录](evidence/k80-gpu-v438-two-te-completion-poll-device-2026-11-20.json) · [源码与回归](evidence/k80-gpu-v438-two-te-completion-poll-offline-2026-11-20.json)
- v439 基于 v437，在 3072 字节的 CDC 帧中优先保留完整会话汇总、终止原因和绘制耗时。空间不足时省略可选的逐帧入队字段，兼容原有字段顺序。18 条 v437／v438 实机行长度回放、16 KiB arm64e 链接、UniXNU `verify` 和启动包回读通过。 [v439 构建与回归](evidence/k80-gpu-v439-cdc-scanout-summary-offline-2026-11-20.json)
- v439 实机收到同一会话的完整绘制统计。12.004 秒内确认 252 次 DSI 完成，16 次写入前拒绝，成功恢复原扫描配置。269 次源暂存平均 0.834 ms，252 次成功传输的帧从开始绘制到可提交平均 6.012 ms，其中包含暂存。已知图像与 fence 通过，334.88 秒后自动回到 TWRP，7 组保护窗口一致。 [v439 实机记录](evidence/k80-gpu-v439-cdc-scanout-summary-device-2026-11-20.json)
- v440 复用 v409 的暂存默认值对照，在 v439 的 2-TE 路径关闭 CPU 源暂存。启动参数、FD、ADT、根镜像和 1,392 个保留链接对象一致。完整链接、UniXNU `verify`、启动包回读和 2-TE 对照回放通过。回放中的关闭暂存一侧由主机合成。 [v440 对照构建与回归](evidence/k80-gpu-v440-two-te-staging-off-offline-2026-11-20.json)
- v440 实机在 12.006 秒内确认 250 次 DSI 完成和 16 次写入前拒绝，成功恢复原扫描配置。直读路径的平均绘制时间为 5.583 ms，完成率为 20.82 次每秒。v439 暂存开启时为 6.012 ms 和 20.99 次每秒。前 500 ms 的 RGB 变化样本分别为 14／14 和 3／14，同场景对照仍待测。暂存继续默认开启。v440 的已知图像与 fence 通过，334.89 秒后自动回到 TWRP，7 组保护窗口一致。 [v440 实机与配对回放](evidence/k80-gpu-v440-two-te-staging-off-device-2026-11-20.json)

v297 的液态玻璃录像和 v438 都来自同一 SHA-256 的 iOS 根镜像。两次串口均记录了 `luma_boost_lph` 的 `BinaryArchiveMiss`，v297 的 Dock 和菜单录像仍拍到模糊效果。当前桌面的液态玻璃表现需要同一场景的画面与 Metal 日志配对复测。 [v297 图像与日志](evidence/k80-gpu-v297-glass-material-device-2026-11-18.json) · [v438 串口归档](evidence/k80-gpu-v438-two-te-completion-poll-device-2026-11-20.json)

### SoC 温度

- v441 复用已固定的小米 14 TSENS 读数逻辑，并按 MiCode K80 设备树选择 19 个 CPU 和 8 个 GPU 传感器。XNU 以只读映射每 250 ms 采样，通过 CDC 的 `th441` 报告热点和有效传感器数量。诊断版跳过专门的 GPU 工作线程，80°C 为本项目试验停止线。 [构建、来源与回归](evidence/k80-gpu-v441-tsens-probe-offline-2026-11-20.json)
- v441 实机串口收到 11 组完整覆盖的样本，CPU 峰值 77.8°C，GPU 峰值 51.9°C。96.29 秒后自动回到 TWRP，7 组保护窗口一致。Recovery 的启动原因和持久记录均未给出复位原因。串口最后一帧仍低于 80°C，提前回收原因待确认。 [v441 实机串口与回收](evidence/k80-gpu-v441-tsens-probe-device-2026-11-20.json)
- v442 保留温度采样和独立看门狗，GPU 只有在获得近期完整样本后才调度，板级启动前再核对。任一有效读数达到 80°C，或 GPU 调度后完整样本超过 1 秒未更新，将请求返回已预设的 Recovery。主机已覆盖热、部分读数、超时和恢复正常采样。16 KiB arm64e 完整链接、UniXNU `verify` 和启动包回读通过。 [v442 构建与回归](evidence/k80-gpu-v442-tsens-guard-offline-2026-11-20.json)
- v443 按 K80 Recovery 读回的四组原厂频点表，在 GPU 调度前把超出的 EPSS 请求降至 1.344／1.7088／1.9392／1.824 GHz。四域都先校验，已经低于上限的请求继续沿用。GPU 调度前的串口确认了四域请求读回和完整温度样本。域 1 的硬件状态曾读到 1.920 GHz，频率状态与上限请求各自记录。 [v443 源码、主机回归和构建](evidence/k80-gpu-v443-epss-cap-offline-2026-11-20.json) · [v443 实机记录](evidence/k80-gpu-v443-epss-cap-device-2026-11-20.json)
- v443 实机通过 GPU 已知图像与 fence。12.005 秒内确认 239 次 DSI 完成和 17 次写入前拒绝，成功恢复原扫描配置，CPU 绘制平均 7.236 ms。29 组完整温度样本的 CPU 峰值 66.8°C、GPU 峰值 56.6°C。334.97 秒后自动回到 TWRP，7 组保护窗口一致。 [v443 温度和显示原始证据](evidence/k80-gpu-v443-epss-cap-device-2026-11-20.json)

### DSI 手动命令路径

v444 沿用 v443 的温控和 EPSS 请求上限。在原 GOP 地址和显示租约下，先排空自刷新，然后复用同地址的单次 `CTL_START`。恢复前核对 FLUSH 清除、CTL 完成、DSI 完成和接口计数增加一次。无法确认完成时保留显示资源。独立 arm64e 内核、打包回读和主机回归通过。该验证只覆盖一笔显示命令。 [v444 源码、构建和回归](evidence/k80-gpu-v444-manual-ctl-offline-2026-11-20.json) · [MiCode 命令模式源码](https://github.com/MiCode/vendor_opensource_display-drivers/blob/3f527f3e55ef27f240507ace3181d13900c3ed7f/msm/sde/sde_encoder_phys_cmd.c)

v444 实机验证了单次手动传输。启动命令后 216 µs 观察到 FLUSH 清除，10.518 ms 确认 CTL 和 DSI 完成，接口计数增加 1，自刷新恢复。GPU 已知图像和 fence 通过。29 组完整样本中，CPU 峰值 71.5°C、GPU 58.6°C。334.89 秒后自动回到 TWRP，7 组保护窗口一致。 [v444 实机记录](evidence/k80-gpu-v444-manual-ctl-device-2026-11-20.json)

v445 在同一手动命令路径上交替提交两块缓冲。只有 CTL、DSI 和接口计数确认本次换帧、两路 VIG 回读均指向新地址且 DSI 空闲，才归还上一块缓冲。会话结束后先恢复原扫描地址，再恢复自刷新。主机用例覆盖正常往返、超时、VIG 未锁存和中断确认失败。16 KiB arm64e 完整链接、UniXNU 校验和启动包回读通过。 [v445 构建与主机回归](evidence/k80-gpu-v445-manual-live-offline-2026-11-20.json)

v445 实机通过 GPU 已知图像和 fence。在 12.001 秒内确认 311 次 DSI 完成，恢复原扫描配置并归还缓冲。v443 在 12.005 秒内确认 239 次，控制器完成率由 19.91 升至 25.91 次／秒。v445 前 500 ms 的 17 次完成中，64 点 RGB 取样无变化。两轮还需配对动态场景和相机采集才能比较实际可见帧率。29 组完整温度样本的峰值为 CPU 67.5°C、GPU 57.0°C。334.87 秒后自动回到 TWRP，7 组保护窗口一致。 [v445 实机串口与回收](evidence/k80-gpu-v445-manual-live-device-2026-11-20.json)

## 文件与工作边界

- `UniXNU-zorn` 维护板级配置、XNU 接口、SoC 代码和试验。优先复用本地 UniXNU、UniXNU-houji、K80 内核与设备树的已固定输入。 [构建与证据入口](build-and-debug.md)
- `uefi-zorn` 维护 FD 板级包、BootShim、DarwinBoot 交接和镜像封装。候选以精确 FD、加载器、ADT、菜单、内核和根镜像绑定实际输入。 [固件仓库](https://github.com/kerrinz/uefi-zorn)
- 工作区 `out/zorn/ios26-feasibility-20261107` 存放 iOS 26 的隔离源码、构建和运行归档。`out/zorn/unattended-active/current.json` 记录当前设备状态。生成镜像和原始日志属于本地工作区。
- 实机仅针对 `92988a43`／`zorn`／slot A。Android、旧系统和 Data 受保护，实际启动采用固定 runner、新范围、独立看门狗和有界 Recovery 返回。 [当前存储布局](storage-unixnu64.md)

已退役平台见[历史 OS 适配记录](archived-os.md)。历史结果继续绑定原始构建。

## 与 UniXNU-Sheng 对比

Sheng 的 i570 记录给出空闲 130 FPS。固定源码的分析器从命令和 swap 采样统计耗时，并将稳定 120 FPS 验收标记为缺少证据。当前用这些公开结果定位差距，最终用同一持续变化场景、同一统计窗口和同一呈现终点比较两台设备。[Sheng i570 记录](https://github.com/UniXNU/UniXNU-sheng/blob/6a3d35c02504b712897799c5481952a61761325d/porting.toml#L180-L184) · [Sheng 帧时序分析器](https://github.com/UniXNU/UniXNU-sheng/blob/6a3d35c02504b712897799c5481952a61761325d/scripts/analyze-sheng-frame-timing.py#L67-L79)

K80 v366 的锁屏记录在 500 ms 内配对了 15 次真实 DSI 完成，其中 6 次检测到 RGB 采样变化。原 2-TE 路径在约 120 Hz TE 下每秒最多触发约 60 次传输。v380 缩短到每个 TE 触发，DSI 能否及时完成并重新就绪仍需实机确认。比较时使用同一场景，记录帧间隔尾延迟、漏帧和撕裂，并区分重复扫描、检测到像素变化的传输和实际完整新帧。 [K80 v366 原始证据](evidence/k80-gpu-v366-early-scanout-cdc-device-2026-11-19.json) · [UniXNU 帧诊断](https://unixnu.com/porting/gpu-diagnostics)

1-TE 候选沿用 500 ms 窗口与 32 次尝试的上限。达到上限时，只在已确认的 DSI 完成记录覆盖前 250 ms 的情况下报告这个固定前缀。v366 历史锁屏样本的前 250 ms 内有 7 次 DSI 完成，6 次采样到像素变化。持续变化场景的屏幕实测与 Sheng 对比仍缺证据。 [离线窗口回归](evidence/k80-gpu-v380-live-one-te-offline-2026-11-20.json)

用 v381 的 1-TE 分支对照 v382，可在相同触发节拍下比较行调度。v366 历史锁屏的 CPU 拷贝中位数为 6.72 ms，95 分位为 12.99 ms。v382 的实际拷贝时间、完整换帧率和撕裂需要新运行记录。 [v382 对照](evidence/k80-gpu-v382-atomic-rows-offline-2026-11-20.json)

v383 与 v382 可在相同 1-TE 节拍和输入下比较采样表复用。几何经常变化的多层场景可能需要逐帧重建相关坐标表。 [v383 对照](evidence/k80-gpu-v383-panel-sampling-offline-2026-11-20.json)

v366 的 15 次窗内换帧中，生产者及提交锁等待的中位数是 7.62 ms，从 DSI 编程到完成的中位数是 13.92 ms。前一个数字合计 GPU 与提交等待，无法单独量化重查提前带来的收益。v383 和 v384 保留相同 1-TE 配置，可用同一场景比较这些阶段。 [v384 对照](evidence/k80-gpu-v384-present-wake-offline-2026-11-20.json)

串口回放已接通 v383／v384 的早报和长包。用 v366 的归档时序重放新版封装时，前 250 ms 核对到 7 次 GPU 路径的 DSI 完成，6 次采样 RGB 变化，生产者及提交锁等待中位数 11.84 ms。这个固定窗口与上面的整段窗口统计范围不同。真实 v370 的归档只有进度行，回放保留该结果。实际 v383／v384 帧率对照仍待新的同场景实机证据。 [回放命令](build-and-debug.md#目录记录与日志)

v385 的收益取决于同场景有多少帧从局部图层开始，以及图层覆盖面积。完整画面填充和恢复到原扫描缓冲的整帧拷贝沿用已有路径。17 份成功恢复的历史串口归档覆盖 294 次窗内 DSI 完成，局部补拷计数均为零。v384／v385 离线复核确认使用同一 1-TE 配置、固件、根和菜单，串口回放现在可以核对补拷计数和 GPU 路径的 CPU 拷贝耗时。 [归档与对照输入](evidence/k80-render-v384-v385-comparison-2026-11-20.json)

v306 留存相机视频的实际采样速率约为 29.94 次/秒，时间戳间隔的最大值为 267 ms。该归档可确认画面出现，持续高帧率仍需时间分辨率足够的独立屏幕观测。 [相机采样证据](evidence/k80-render-v384-v385-comparison-2026-11-20.json)

主机 AVFoundation 枚举到当前 USB 相机的 9 种分辨率和 87 组帧率范围，各分辨率的最高模式均约 30 FPS。该相机可观察启动和桌面，接近 120 FPS 的换帧对比仍需更密的光学采样。 [实际相机模式](evidence/k80-host-usb-camera-modes-2026-11-20.json)

新增 `ScreenProbe` 作为 K80 与 Sheng 的固定 Metal 场景。应用通过 CAMetalLayer 自动呈现变化画面，在三条扫描带写入可独立识别的同帧编号。两种应用 ABI 已离线链接，Mac Apple M4 离屏绘制和视频回放验证了重复、错序、CRC 错误和扫描带不一致的判断。两台设备上的实际启动、共同场景下的完整帧率和撕裂仍待测。 [精确构建与回归证据](evidence/k80-metal-screen-probe-offline-2026-11-20.json) · [回放命令](build-and-debug.md#同场景的屏幕观测)

ScreenProbe v2 保留 10 秒测量窗口，为结束标记提供独立的有限重试及呈现确认。双 ABI 从相同输入离线链接，Apple M4 的着色器读回与初版逐字节一致。回放已通过错版、命令未排空、标记缺失和回调超时测试。 [v2 源码与回归证据](evidence/k80-metal-screen-probe-window-v2-offline-2026-11-20.json)

ScreenProbe v3 在预热画面与应用日志中写入同一个运行编号。主机回放能识别同一构建、相同帧号的两段录像被配错日志。Apple M4 的测量样本和结束标记与 v2 逐像素一致。 [v3 双 ABI 构建与回放证据](evidence/k80-metal-screen-probe-run-v3-offline-2026-11-20.json)

K80／Sheng 的 v3 配对回放采用相同的 8 秒录像窗口，由扫描带一致的帧号前进计算下界，按有序呈现限定上界。主机回归覆盖 K80 高于、低于、区间重叠，以及日志错配、录像重复、乱序和窗长不足。真实相机时钟、精确启动项和整屏结果仍需实录。 [配对回放证据](evidence/k80-sheng-screen-probe-comparison-offline-2026-11-20.json)

v408 至 v411 的 CDC 可把 `st408` 暂存统计与 `ls400` 放在同一行。新版回放核对两个字段的会话起点、保留原始 CDC 的哈希，并用 ScreenProbe 构建对、K80 应用日志哈希和运行编号关联 Sheng 光学对比报告。合成采集覆盖完整 10 秒测量窗，并拒绝错配的启动、会话、应用日志和构建对。 [回放回归与精确输入](evidence/k80-screen-probe-staged-cdc-offline-2026-11-20.json)

v408、v409 和 v411 已按实际链接输入完成持续扫描离线预检。三者使用同一只读根镜像，32 GiB 完整哈希已重算。预检核对 12 秒扫描窗口、1,536 次尝试上限、7 秒看门狗预留，以及独立的 300 秒看门狗和 600 秒主机回收预算。ScreenProbe 真机启动、沙盒读取与 K80／Sheng 录像仍待验证。 [持续扫描预检](evidence/k80-render-sustained-preflight-2026-11-20.json)

ScreenProbe v5 为 K80 和 Sheng 记录同一套 120 Hz 请求下的实际应用回调间隔、提交槽满、drawable 等待、编码失败和跨截止点次数。探针沿用 v4 的 10 秒测量窗与光学标记，可将节拍日志和同次 v413 CDC、Sheng 光学报告关联。双 ABI 已离线链接，真实屏幕输出仍待测量。 [探针构建与回归](evidence/k80-screen-probe-pacing-offline-2026-11-20.json)

ScreenProbe v6 修复编码后跨过截止点时的提交槽双重归还。Apple M4 离屏回归在 v5 捕捉到未入队命令的完成回调，v6 仅允许收到已交接槽位的回调更新结果。六条提交分支通过，成功帧在三条扫描带均读到帧号 7。K80 与 Sheng 的 v6 均已离线链接。 [槽位交接回归](evidence/k80-screen-probe-slot-offline-2026-11-20.json)

保留的 ScreenProbe v419 双 ABI 应用包已分别完成本地签名和资源封装校验。K80 和 Sheng 两份包的着色器、场景标识和应用元数据一致。两台实机的安装、前台启动和完整屏幕录像仍需验证。 [v419 应用包记录](evidence/k80-metal-screen-probe-v419-local-signature-offline-2026-11-20.json)

v446 将 K80 扫描计划提前 10 秒发布。独立根镜像包含 ScreenProbe、以 mobile 身份运行的一次性前台启动程序，以及该应用的 Metal 客户端条目。启动程序核对注册路径和同次启动的计划，再请求前台启动。两份应用复用同一场景与着色器，通过本地签名校验。离线 HFSX 副本已核对新增文件的数字所有权、签名和文件系统，原镜像摘要一致。 [v446 精确构建与根镜像](evidence/k80-gpu-v446-screen-probe-foreground-offline-2026-11-20.json)

v447 将 110 个 4 KiB 差分页接入现有 K80 UFS 根设备读取路径。发布只读设备之前逐页校验磁盘原始内容。每次命中差分页时重新校验原页，只从内核常量复制替换后的读取结果。原始根的 ADT 标识、窗口、保护范围和 GPU 温控继续使用已经验证的输入。16 KiB arm64e 构建、全量链接、两份看门狗标志的回读和差分页主机回归通过。 [v447 精确构建与保护范围](evidence/k80-gpu-v447-screen-probe-ram-root-offline-2026-11-20.json)

v447 实机串口的 30 帧均报告从 RAM 叠加层返回过替换页。GPU 已知图像与 fence 通过，12.005 秒内确认 311 次 DSI 完成并恢复原扫描配置。相机选取的画面仍显示锁屏，串口未收到 ScreenProbe 启动状态或应用计时。29 组完整温度样本的峰值为 CPU 67.1°C、GPU 55.5°C。334.20 秒后自动返回 TWRP，7 组保护窗口一致。 [v447 实机、相机和回收证据](evidence/k80-gpu-v447-screen-probe-ram-root-device-2026-11-20.json)

v448 沿用已验证的 RAM 根和原应用包。新增串口字段 `sp448`，根据实际执行路径和进程身份记录启动器与应用的执行、计划读取及启动器结果。主机回归覆盖执行路径、身份不匹配、异常及分段写入，并校验剥离字段后原始串口字节保持一致。9 个 arm64e 对象重编，完整内核链接和启动包回读通过。 [v448 精确构建与回归](evidence/k80-gpu-v448-screen-probe-launch-offline-2026-11-20.json)

v448 实机确认启动器镜像激活返回零，仍缺少用户态计划读取、启动器结果和应用执行记录。该内核返回先于完整的签名检查和新线程放行。显示记录报告在 272 次就绪检查后到达等待期限，扫描窗口未开始。GPU 已知图像与 fence 通过，温度峰值 CPU 60.5°C、GPU 51.5°C，334.12 秒后自动回到 TWRP，7 组保护窗口一致。 [v448 实机串口与回收](evidence/k80-gpu-v448-screen-probe-launch-device-2026-11-20.json)

v449 的 `sp449` 字段补齐了两条 XNU 执行路径的实际签名检查结果和新线程放行结果，也记录显示线程等待就绪、发布计划及进入测量窗口的阶段。沿用同一只读根镜像、ScreenProbe 应用包及显示准入条件。16 KiB arm64e 构建重编 9 个对象，以 1400 个对象完成全量链接，启动包读回验证了 FAT、FD、ADT、启动器及两份看门狗标记。主机回归检查了进程身份、阶段和串口归档的字节保留。 [v449 精确构建与离线证据](evidence/k80-gpu-v449-screen-probe-stages-offline-2026-11-20.json)

v449 实机确认启动器通过签名检查并由内核放行线程。显示线程发布计划并进入测量窗口，12.004 秒内完成 314 次 DSI 传输，随后恢复原扫描配置。串口未观测到启动器读取计划、退出状态或 ScreenProbe 应用激活。相机后段的两个抽样画面均为锁屏，使此次观察无法计算交互 UI 的实际 FPS。已知图像及 GPU fence 通过，CPU 与 GPU 温度峰值分别为 64.4°C、55.5°C，333.92 秒后自动返回 TWRP，7 组保护窗口一致。 [v449 实机串口、相机与回收证据](evidence/k80-gpu-v449-screen-probe-stages-device-2026-11-20.json)

v449 的显示组件配方只生成了 ScreenProbe sysctl 描述符，XNU 启动表没有对应条目。v450 将同一个只读节点移到使用 `XNU_KERNEL_PRIVATE` 的 `kern_newsysctl.c`，原显示组件继续提供处理函数，并保留实际链接的 SpringBoard 启动参数观察。编译器预处理与链接符号表均验证了启动期注册。16 KiB arm64e 构建重编 8 个对象、链接 1400 个对象，启动包复核了原 FD、ADT、根镜像绑定和两份看门狗标记。 [v450 精确构建与注册回归](evidence/k80-gpu-v450-screen-probe-sysctl-offline-2026-11-20.json)

v450 实机确认启动器先进入只读 sysctl 处理函数轮询，计划发布后收到同次启动的计划。LaunchServices 返回的 bundle URL 未通过启动器核对，现有状态码无法区分缺少记录和记录路径不匹配。相机两个样本仍为锁屏，尚无实际 UI FPS。GPU 已知图像与 fence 通过，12.000 秒内完成 301 次 DSI 传输并恢复原配置。CPU 峰值 68.0°C，GPU 峰值 57.0°C，334.45 秒后自动回到 TWRP，7 组保护窗口一致。 [v450 实机、相机与回收记录](evidence/k80-gpu-v450-screen-probe-sysctl-device-2026-11-20.json)

v451 为 K80 和 Sheng 的 ScreenProbe 新构建补齐 iPhoneOS 包元数据，保留应用启动后的真实 Metal 设备探测。两种 ABI 的渲染源码和着色器分别与 v446 一致，K80 启动器二进制字节不变。独立 HFSX 克隆通过文件系统、签名和所有权检查。110 个 4 KiB 差分页完整重放出该克隆，原磁盘根和保护边界继续使用原摘要。16 KiB arm64e 内核重新编译受影响对象并链接了全量 1400 个对象。 [v451 精确构建与回归证据](evidence/k80-gpu-v451-screen-probe-metadata-offline-2026-11-20.json)

v451 实机已收到同次启动的显示计划，但 LaunchServices 路径校验仍失败，应用没有激活。相机两个抽样均为锁屏。12.001 秒内完成 330 次 DSI 传输并恢复原配置，已有计数无法给出实际 UI FPS。GPU 已知图像与 fence 通过，CPU 与 GPU 温度峰值分别为 66.4°C、56.6°C，332.83 秒后自动返回 TWRP，7 组保护窗口一致。K80 已保留启动源码可确认 `/private/var` 是独立 RAMFS，Houji 的同代源码也包含系统应用注册流程，后续须在运行时核对实际缓存挂载。 [v451 实机证据](evidence/k80-gpu-v451-screen-probe-metadata-device-2026-11-20.json) · [K80 RAMFS 源码审计](evidence/k80-CPU-lsd-config-audit-2026-11-12.json)

v452 在计划发布前尝试准备 ScreenProbe 的 LaunchServices 记录。启动器先核对应用与可执行文件来自只读根，再验证 `/private/var` 及两个缓存路径属于同一 RAMFS。记录缺失且挂载验证通过时，沿用 Houji 的系统及内部应用注册范围，完成后重新核对 bundle URL 才提交前台请求。八个主机挂载测试通过，两个 ABI 的测量包与 v451 字节一致。112 张 4 KiB 差分页经过完整重放，16 KiB arm64e 内核和启动包均完成核验。 [v452 构建、来源与挂载回归](evidence/k80-gpu-v452-screen-probe-registration-offline-2026-11-20.json)

v452 实机在读取计划前返回 `bundle_registration_mismatch`。此状态覆盖记录冲突、磁盘包或挂载校验失败、重建被拒绝和重建后查找失败，暂无法确认注册调用是否执行。显示线程停在就绪等待，未发布计划，也没有进入 DSI 测量。相机两个抽样均为锁屏。GPU 已知图像与 fence 通过，CPU 和 GPU 峰值分别为 66.4°C、55.5°C，335.30 秒后自动返回 TWRP，7 组保护窗口一致。 [v452 实机串口与回收证据](evidence/k80-gpu-v452-screen-probe-registration-device-2026-11-20.json)

v453 沿用 v451 的应用和只读根，将原有 64 点 RGB 采样扩展到整个 DSI 测量窗口。持有显示写者锁时比较待显示缓冲和当前缓冲，并且只在传输完成后增加计数。串口 `rgb453` 与同一行的 DSI 会话起点、完成数及首尾完成时间一并验证。回放覆盖无变化、已观测变化、计数不符、重复字段及越界时间。8 个 arm64e 对象重编并链接完整内核，FAT 和启动包回读通过。该计数只说明采样点变化，整屏 FPS 仍由动态场景及光学证据验证。 [v453 精确构建与串口回放](evidence/k80-gpu-v453-sampled-scanout-offline-2026-11-20.json)

v453 实机在 12.001 秒窗口内完成 317 次 DSI 传输，全部完成传输都有 RGB 采样，其中 189 次观察到变化，相当于窗口内 15.75 次变化/秒。相机抽样为锁屏，ScreenProbe 仍未通过 LaunchServices 路径校验。该结果覆盖锁屏的扫描缓冲，交互 UI 的整屏 FPS 和 Sheng 同场景对比尚未取得。GPU 已知图像与 fence 通过，CPU 与 GPU 峰值分别为 70.7°C、57.4°C，334.92 秒后自动回到 TWRP，7 组保护窗口一致。 [v453 实机串口、相机和回收](evidence/k80-gpu-v453-sampled-scanout-device-2026-11-20.json)

v454 保留 v452 的注册范围和挂载判定，也保留 v453 的 RGB 计数。启动器分别报告 URL 冲突、只读应用验证失败、挂载验证失败、注册 API 缺失、注册拒绝及注册后查找失败。两端签名应用与 v452 字节一致，更新仅进入启动器和串口状态处理。构建重新核对了 BSD 编译配方实际使用的头文件，9 个受影响对象重新编译，完整内核和启动包验证通过。 [v454 构建与串口回归](evidence/k80-gpu-v454-registration-reasons-offline-2026-11-20.json)

v454 实机通过只读应用及 RAMFS 挂载校验，LaunchServices 重建返回成功，随后的查询仍未返回预期 URL。显示窗口完成 290 次 DSI 传输，173 次 RGB 采样变化，约 14.40 次变化/秒。相机抽样仍是锁屏，尚无交互 UI 的整屏 FPS。GPU 已知图像和 fence 通过，CPU、GPU 峰值分别为 66.5°C、56.3°C，334.75 秒后自动返回 TWRP，7 组保护窗口一致。 [v454 实机串口、相机与回收](evidence/k80-gpu-v454-registration-reasons-device-2026-11-20.json)

v455 启动器沿用同一重建操作，改为在有效的测量计划内短时重新查询缺失的记录。查询发生 URL 冲突时立即退出，发送前台请求前重新核对启动截止时间。112 个差分页的重放、7 个 arm64e 对象的重编、完整内核链接、启动器签名和启动包回读均已通过。 [v455 启动器改动](../patches/gpu/ios26-registry-settle455/launcher-settle.patch) · [精确构建与核验](evidence/k80-gpu-v455-registry-settle-offline-2026-11-20.json)

v455 实机启动器已进入计划等待，显示准入最终超时，未发布计划，因此本轮未执行计划内的应用重新查询，也没有 DSI 或 RGB 窗口样本。串口另有 14 组呈现样本可配对至真实的 GPU backing 完成 fence，并报告 CPU 拷贝返回。它们未覆盖全部显示准入条件。相机抽样为锁屏。已知图像与 fence 通过，CPU、GPU 峰值为 66.4°C、57.4°C，334.85 秒后自动回到 TWRP，7 组保护窗口一致。 [v455 实机串口、相机与回收](evidence/k80-gpu-v455-registry-settle-device-2026-11-20.json)

v453、v454、v455 的归档显示，呈现帧号第一次超过 2 分别出现在串口进度序号 21、22、25。序号对照反映相对观察顺序，尚不能归因于注册调用。v456 将 LaunchServices 准备移到测量计划通过验证之后，保留既有显示准入及 RAMFS 检查。签名、112 个差分页全流重放、7 个 arm64e 对象重编和完整启动包核验通过。 [v456 构建与顺序对照](evidence/k80-gpu-v456-registry-after-plan-offline-2026-11-20.json)

v456 实机开启了显示窗口，启动器读到计划后返回 `plan_too_late_or_invalid`。本轮状态码无法区分首次计划校验失败与注册阶段超过截止时间。固定窗口内完成 300 次 DSI 传输，169 次 RGB 采样变化，约 14.08 次变化/秒。相机抽样仍为锁屏。GPU 已知图像与 fence 通过，CPU、GPU 峰值分别为 71.1°C、59.0°C，334.24 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v456 实机串口、相机与回收](evidence/k80-gpu-v456-registry-after-plan-device-2026-11-21.json)

v457 保留首次计划错误码，并另行记录应用注册准备和注册查询超过截止时间。旧状态和两个新增状态均通过 C 解码及串口回放回归。新版启动器使用原签名配置，112 个差分页已全流重放，9 个 arm64e 对象重编并完成完整内核链接及启动包回读。 [v457 启动器与串口改动](../patches/gpu/ios26-registry-deadline457/) · [精确构建与回归](evidence/k80-gpu-v457-registry-deadline-offline-2026-11-21.json)

v457 实机确认同次测量计划起初通过校验，注册准备成功返回时已超过前台启动截止时间，尚未进入后续 URL 查询。该记录没有分别计量准备阶段的内部调用。显示窗口完成 317 次 DSI 传输，192 次 RGB 采样变化，约 16.00 次变化/秒；相机抽样仍为锁屏。GPU 已知图像与 fence 通过，CPU、GPU 峰值为 70.3°C、57.8°C，334.84 秒后自动回到 TWRP，7 组保护窗口一致。 [v457 实机串口与回收](evidence/k80-gpu-v457-registry-deadline-device-2026-11-21.json)

v458 启动器只向 LaunchServices 提交已核验的 ScreenProbe 应用 URL，保留 RAMFS、同次计划及启动截止检查。调用形态参照 uikittools-theos 的历史源码，同一文件在 iOS 较新版本走另一条分支。arm64e 启动器签名、C 状态码、八项挂载条件和串口回放检查均通过；112 个差分页完整重放，9 个对象重编并完成内核链接和启动包回读。参考文件 SHA-256 为 `b7cb831099720fb16bf032eec98f589e3eb85317faeca8a708d4a5a0d2d99f85`。 [v458 精确构建与回归](evidence/k80-gpu-v458-registry-single-bundle-offline-2026-11-21.json) · [上游固定提交](https://github.com/coolstar/uikittools-theos/blob/a7cdff92848aa59c9e5b5ee8bffafbcaaf2ac09d/uicache.mm#L198-L201)

v458 实机通过同次计划校验，LaunchServices 提供 URL 注册接口但对该单包请求返回失败。启动器停在注册阶段。锁屏窗口完成 316 次 DSI 传输，183 次 RGB 采样变化，约 15.24 次变化/秒；交互 UI 的实际 FPS 尚未取得。GPU 已知图像与 fence 通过，CPU、GPU 峰值分别为 68.7°C、57.4°C，334.07 秒后自动回 TWRP，7 组保护窗口读回一致。 [v458 实机串口与回收](evidence/k80-gpu-v458-registry-single-bundle-device-2026-11-21.json)

v459 依据 Procursus 的应用字典接口，提交已经校验的包标识、只读路径和实际分配的内存应用容器。容器路径须位于指定应用目录并匹配 `/private/var` 的 RAMFS 文件系统身份。主机回归覆盖容器缺失、路径前缀冲突、不同文件系统身份和非 RAMFS。112 个差分页全流重放，9 个对象重编，完整内核链接、启动包回读和新旧串口格式回放均通过。参考文件 SHA-256 为 `0018c2d2878eb99d742f117987094586001b6a3f70b56682a5f2ea624cf988e0`。 [v459 构建与回归](evidence/k80-gpu-v459-registry-dictionary-offline-2026-11-21.json) · [上游固定提交](https://github.com/ProcursusTeam/uikittools-ng/blob/6b84d79261186d070b54efa9a39850f108b52239/uicache.m#L324-L357)

v459 实机进入 iOS 锁屏，GPU 已知图像与 fence 通过。启动器收到有效计划，但容器准备返回 `registry_bundle_container_unavailable`，应用注册字典尚未提交。实机状态码未定位容器准备中的具体失败点。约 12 秒的显示窗口完成 312 次 DSI 传输，184 次 RGB 采样变化，约 15.33 次变化/秒。用户报告成功进入系统并操作，交互时仍明显卡顿。现有串口窗口和相机抽样未对齐到该操作时段，交互 UI 的实际 FPS 尚未取得。CPU、GPU 采样峰值分别为 69.9°C、58.2°C，约 334.17 秒后自动回到 TWRP。 [v459 实机串口、相机与回收](evidence/k80-gpu-v459-registry-dictionary-device-2026-11-21.json)

v460 移除水平缩放对相邻像素的相等判断。固定点插值在两个输入相等时恒等，零权重仍直接返回首像素，避免在右边界读取下一像素。六种画面逐像素一致，裁剪、重复行和对齐回归通过，ASan 与 UBSan 未报错。主机动态渐变与噪声场景的绘制中位数分别从 5.439 降至 5.132 ms、5.415 降至 5.100 ms，纯色场景从 1.177 升至 1.216 ms。重编 8 个 16 KiB arm64e 对象，完整链接 1,400 个对象，UniXNU `verify`、FAT、启动包与双看门狗标记回读通过。 [v460 固定构建与对照](evidence/k80-gpu-v460-horizontal-filter-offline-2026-11-21.json)

v460 实机通过已知图像与 fence 2，12.004 秒内完成 323 次 DSI 传输，其中 186 次检测到 RGB 采样变化。平均绘制耗时为 7.559 ms，v459 为 7.684 ms。两次测量均未启动 ScreenProbe，缺少配对动态场景，不能据此确认改动提高了实际 UI 帧率。CPU、GPU 温度峰值为 64.4°C、51.9°C，334.87 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v460 实机与串口对照](evidence/k80-gpu-v460-horizontal-filter-device-2026-11-21.json)

v461 将容器准备失败细分为框架、接口、分配、URL、路径及文件系统错误，并单独报告 POSIX 路径不存在或访问拒绝。沿用签名权益、只读根和 RAMFS 检查。主机测试覆盖各失败分支，112 个根镜像差分页已完整重放，9 个 arm64e 对象重编，完整链接和启动包核验通过。实机确认分配接口已调用并返回空对象，未命中单独识别的 POSIX 错误，应用注册字典未提交。已知图像与 fence 2 再次通过，确认 305 次 DSI 传输和 173 次 RGB 采样变化，334.94 秒后自动回到 TWRP，7 组保护窗口一致。CPU、GPU 峰值分别为 65.6°C、51.9°C。 [v461 构建与回归](evidence/k80-gpu-v461-registry-container-offline-2026-11-21.json) · [v461 实机结果](evidence/k80-gpu-v461-registry-container-device-2026-11-21.json)

v462 在每次确认 DSI 完成后记录排队至开始绘制、绘制完成至显示编程、编程至确认完成三段耗时。三段统计只随同一会话的完整传输计数发布。主机通过时间顺序、旧串口兼容、会话及计数不一致等回归。重编 8 个 16 KiB arm64e 对象，完整链接、UniXNU `verify` 和启动包独立回读通过。实机在 12.004 秒内确认 309 次传输，三段平均为 14.493、0.102、12.668 ms，平均绘制耗时为 7.609 ms。已知图像和 fence 2 通过，CPU、GPU 峰值为 63.7°C、52.3°C，334.78 秒后自动回到 TWRP。 [v462 固定构建与回归](evidence/k80-gpu-v462-completed-transfer-timing-offline-2026-11-21.json) · [v462 实机计时](evidence/k80-gpu-v462-completed-transfer-timing-device-2026-11-21.json)

v463 将正常手动 DSI 传输的完成查询由 1 ms 改为 500 µs 阻塞等待，保持 50 ms 截止时间、DMA 完成判定和恢复路径。主机对照覆盖错开查询点的完成、超时和资源保留。实机平均编程至确认完成降至 12.542 ms，传输数从 309 降至 301。两轮未得到匹配的动态场景，继续以 v462 作为后续帧率候选基线。GPU 已知图像与 fence 2 通过，CPU、GPU 峰值为 62.8°C、51.5°C，333.92 秒后自动回到 TWRP。 [v463 固定构建](evidence/k80-gpu-v463-manual-completion-poll-offline-2026-11-21.json) · [v463 实机对照](evidence/k80-gpu-v463-manual-completion-poll-device-2026-11-21.json)

v464 在 v462 上为同一个 ScreenProbe 测试启动器加入 Procursus 公开构建所声明的 MCM 访问权限。签名回读确认仅增加这一项，并保留只读根、同一 RAMFS、预期应用 ID 和有界启动检查。112 个根镜像差分页已全流回放，7 个 arm64e 对象重编，完整内核链接与启动包独立回读通过。 [v464 固定构建](evidence/k80-gpu-v464-registry-container-access-offline-2026-11-21.json) · [上游固定权限清单](https://github.com/ProcursusTeam/uikittools-ng/blob/6b84d79261186d070b54efa9a39850f108b52239/uicache.plist#L12-L13)

v464 实机的容器分配和文件 URL 校验均通过，随后返回 `registry_container_path_mismatch`，注册字典尚未提交。相机两次抽样为 iOS 锁屏。GPU 已知图像与 fence 2 再次通过，窗口内确认 324 次 DSI 传输。CPU、GPU 峰值为 63.6°C、52.3°C，334.46 秒后自动回到 TWRP，7 组保护窗口一致。 [v464 实机串口与相机](evidence/k80-gpu-v464-registry-container-access-device-2026-11-21.json)

v465 使用 VFS `realpath` 解析已分配容器，再核对应用容器子树和 RAMFS 身份。主机复现了 Foundation 返回 `/var/folders` 而 VFS 返回 `/private/var/folders` 的差异。启动器回归覆盖合法别名、符号链接逃逸、路径不可解析及文件系统不匹配。沿用 v464 签名权限，112 个差分页全流重放，7 个 16 KiB arm64e 对象重编，完整链接、启动包回读和单次试验离线核验通过。[v465 固定构建与回归](evidence/k80-gpu-v465-registry-container-path-offline-2026-11-21.json)

v465 实机通过容器路径校验，并在前台请求前按预期路径查到 ScreenProbe。`openApplicationWithBundleID:` 返回失败，应用没有执行。相机抽样仍为锁屏。已知图像和 fence 2 通过，确认 325 次 DSI 传输，334.24 秒后自动回到 TWRP，7 组保护窗口一致。CPU、GPU 峰值为 63.6°C、51.9°C。 [v465 实机记录](evidence/k80-gpu-v465-registry-container-path-device-2026-11-21.json)

v466 为同一个测试启动器加入 Procursus 公开签名清单中的一项 FrontBoard 启动权限。应用、启动器源码与显示配置沿用 v465。签名回读、112 个差分页全流回放、7 个 16 KiB arm64e 对象重编、完整链接及启动包独立回读通过。 [v466 固定构建](evidence/k80-gpu-v466-registry-foreground-access-offline-2026-11-21.json) · [上游固定权限清单](https://github.com/ProcursusTeam/uikittools-ng/blob/6b84d79261186d070b54efa9a39850f108b52239/uicache.plist#L16-L17)

v466 实机的前台请求仍返回失败，ScreenProbe 未执行。相机抽样为锁屏，旧接口的布尔返回值不能确定拒绝原因。GPU 已知图像和 fence 2 通过，确认 316 次 DSI 传输，335.01 秒后自动回到 TWRP，7 组保护窗口一致。CPU、GPU 峰值为 65.6°C、52.7°C。 [v466 实机结果](evidence/k80-gpu-v466-registry-foreground-access-device-2026-11-21.json)

v467 在验证同一应用路径后，通过 WebKit 公开声明的 FrontBoard 服务发起一次默认选项请求。回调区分服务不可用、超时、系统报告锁定、其他拒绝及缺少进程句柄。主机使用异步回调验证成功、拒绝、嵌套锁定原因、超时和重复回调；旧串口回放及六种新结果通过。沿用 v466 签名权益，112 个根差分页全流回放，9 个 16 KiB arm64e 对象重编，完整链接、启动包回读和单次试验离线核验通过。 [v467 固定构建](evidence/k80-gpu-v467-foreground-result-offline-2026-11-21.json) · [WebKit 固定接口声明](https://github.com/WebKit/WebKit/blob/a984be0fb37d9428c4bdfa7ca7d86755836a44e0/Source/WebKit/Platform/spi/ios/FrontBoardServicesSPI.h#L41-L55)

v467 的 23 条有效实机串口记录显示 FrontBoard 回调返回拒绝，ScreenProbe 未执行，已知图像和 fence 2 通过。宿主磁盘写满使录像、完整 DSI 汇总和原运行器的收尾归档缺失。设备通过原看门狗返回 TWRP。独立的后续只读归档确认设备身份和七组保护窗口一致，原单次启动记录保留，没有重试。运行器现会在消耗启动凭据前实际预占 16 MiB 归档空间，在 Recovery 回读或异常收尾前释放。主机通过了真实分配、打开文件时报空间不足、同步时失败和清理测试。 [v467 串口和补做的只读归档](evidence/k80-gpu-v467-foreground-result-device-2026-11-21.json) · [空间预留回归](../scripts/check-zorn-recovery-archive-space.py)

机主报告刚才的镜像能进入 iOS，实机操作时仍明显掉帧。机主观察暂未绑定到归档中的操作时间窗和精确构建。ScreenProbe 的前台请求结果只适用于该测试应用。该轮没有测得真实交互界面的 FPS。

v468 仅从已核验的测试启动器收集前台调用返回的错误域和代码，并将同次拒绝与串口结果关联。主机验证了旧记录兼容、负数错误码、重复字段、跨记录不一致和无关结果拒绝。114 个根差分页全流回放，9 个 16 KiB arm64e 对象重编，完整链接、启动包独立回读和单次试验离线核验通过。实际归档目录完成 16 MiB 预占和同时写入 1 MiB 的宿主验证。 [v468 固定构建](evidence/k80-gpu-v468-foreground-error-detail-offline-2026-11-21.json)

v468 单次实机启动取得 30 条完整 CDC 进度记录和同次 GPU 已知图像、fence 2。ScreenProbe 未执行，前台服务和底层应用错误域各返回代码 `4`，重复十次的日志记录一致，具体拒绝原因仍未确认。DSI 完整窗口 12.001 秒内确认 321 次传输，其中 RGB 网格变化 186 次。首尾完成间隔 9.634 秒，期间 320 个完成间距对应 33.22 次传输/秒。逐帧平均入队至开始绘制 14.18 ms，绘制 7.40 ms，绘制完成至显示编程 0.10 ms，显示编程至确认传输 12.55 ms。入队等待可能和前一帧的处理重叠。实机未得到可用于交互 UI 帧率的同场景光学记录。CPU、GPU 峰值为 62.0°C、51.5°C，334.93 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v468 实机串口与回收](evidence/k80-gpu-v468-foreground-error-detail-device-2026-11-21.json)

v469 把 K80 iOS 26 的默认缩放线程从 3 个增到 5 个，继续支持 `fb_threads` 覆盖。两组线程数均在原生领行代码上通过 ASan 和 UBSan，覆盖完整画面、裁剪、迟到的辅助线程及逐像素一致性。8 个 16 KiB arm64e 对象重编，1,400 个对象完整链接。宿主空间恢复后，使用原链接结果重新封装，UniXNU `verify` 和独立启动包回读通过。 [v469 固定构建和回归](evidence/k80-gpu-v469-presenter-workers-offline-2026-11-21.json)

v469 的 12.010 秒窗口内确认 304 次 DSI 传输，178 次 RGB 网格变化。平均绘制耗时由 v468 的 7.40 ms 降至 5.19 ms，编程至确认 DSI 完成由 12.55 ms 变为 12.68 ms。首尾完成间隔内的传输完成率由 33.22 降至 30.68 次/秒。两轮 ScreenProbe 均未进入前台，动态画面未匹配，保留 v468 作为显示对照基线。GPU 已知图像和 fence 2 通过，CPU、GPU 峰值为 62.4°C、51.1°C，334.96 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v469 实机记录](evidence/k80-gpu-v469-presenter-workers-device-2026-11-21.json)

按同一窗口扣除已成功帧中串行的绘制、显示编程和 DSI 等待后，v468 和 v469 分别剩余 5.56 秒、6.55 秒。剩余时间还包含首帧前的等待，逐帧入队等待可能和上一帧重叠。当前呈现租约要求整条 ring 的尾 fence 已完成，呈现线程在每帧后还同步清理可回收的 IOSurface 缓冲。下一轮需分别计量这两项与队列空闲时间，确定哪段抵消了缩放收益。

v470 沿用 v468 的三线程与手动 DSI 路径。从已确认的传输完成采到下一次成功帧的绘制开始，分别累加队列空闲、GPU 进展等待、显示写锁进展等待和 `MiniIOSurfaceClearKept` 耗时。仅在覆盖完整相邻帧总体且区间有效时发出 `pg470`。主机验证了 3,072 字节报文容量、可选日志回退、旧 CDC 兼容和损坏记录拒绝。8 个 16 KiB arm64e 对象重编，完整链接、UniXNU `verify` 和独立回读通过。 [v470 固定构建](evidence/k80-gpu-v470-presenter-gap-cdc-offline-2026-11-21.json)

v470 在 12.001 秒内完成 326 次 DSI 传输，其中 190 次检测到 RGB 网格变化。325 个相邻帧间隔的均值为 10.30 ms。其中显式等待 GPU 进展 4.48 ms，清理 IOSurface 0.74 ms，队列空闲 0.50 ms，显示写锁进展等待为 0，剩余 4.58 ms 尚未归因。GPU 进展统计只覆盖显式等待，提交锁的阻塞时间可能包含在剩余时间内。已知图像和 fence 2 通过，CPU、GPU 峰值为 62.4°C、51.9°C，334.91 秒后自动回到 TWRP，7 组保护窗口一致。ScreenProbe 仍未进入前台，实际 UI 帧率待测。 [v470 实机证据](evidence/k80-gpu-v470-presenter-gap-cdc-device-2026-11-21.json)

v471 将既有 v425 的非阻塞 GPU 提交锁和解锁唤醒接入 v470。忙时释放呈现注册锁，仍在真正拿到提交锁后检查尾 fence 和资源生命周期。原生竞态回归以 ASan、UBSan 和 TSan 通过，8 个 16 KiB arm64e 对象重编，1,400 个对象完整链接。打包空间恢复后，UniXNU `verify`、独立读回与单次试验离线门禁通过。 [v471 固定构建](evidence/k80-gpu-v471-presenter-issuer-offline-2026-11-21.json)

v471 在 12.012 秒内确认 320 次 DSI 传输和 187 次 RGB 网格变化。319 个相邻帧间隔平均 10.48 ms，v470 为 10.30 ms。GPU 显式等待从 4.48 升至 8.63 ms，未归因部分从 4.58 降至 0.48 ms，符合提交锁阻塞改为显式等待的预期。两轮都缺少匹配的动态场景，实际 UI 加速仍待验证。GPU 已知图像和 fence 2 通过，CPU、GPU 峰值为 63.6°C、52.3°C，334.76 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v471 实机记录](evidence/k80-gpu-v471-presenter-issuer-device-2026-11-21.json)

v472 仅在呈现端已观察到应用操作尚未结束时，随 GPU 提交锁归还发布操作结束的唤醒。唤醒后继续检查真实 fence 和资源。回归覆盖无观察者、操作未结束、结束时 fence 不变和仍有待完成资源。ASan、UBSan、TSan、16 KiB arm64e 完整链接、UniXNU `verify`、独立启动包回读和单次试验离线门禁通过。 [v472 固定构建](evidence/k80-gpu-v472-presenter-operation-wake-offline-2026-11-21.json)

v472 在 12.000 秒内确认 312 次 DSI 传输和 187 次 RGB 网格变化。311 个相邻帧间隔的均值为 10.99 ms，显式 GPU 进展等待为 9.20 ms，v471 的两项均值分别为 10.48 ms 和 8.63 ms。这两轮缺少匹配的动态场景和唤醒次数，当前实机记录没有观察到等待缩短。GPU 已知图像和 fence 2 通过，CPU、GPU 峰值为 63.0°C、53.5°C，334.87 秒后自动回到 TWRP，7 组保护窗口读回一致。实际 UI 帧率仍待实测。 [v472 实机记录](evidence/k80-gpu-v472-presenter-operation-wake-device-2026-11-21.json)

v473 在当前帧的私有像素快照完成、GPU 读取租约释放且显示会话未到期后，提前开放既有第二槽。下一帧的 GPU 工作可在当前帧的 CPU 缩放期间推进。已有 DSI 开槽回调保留，成功帧在实际传输确认后退役队首。会话到期或状态不明时关闭新入队资格，已持有的引用继续按原路径处理。主机用原生队列逻辑覆盖一个后继帧、到期、FIFO 和普通呈现回退。8 个 16 KiB arm64e 对象重编，完整链接、UniXNU `verify`、独立回读和单次试验离线门禁通过。 [v473 固定构建](evidence/k80-gpu-v473-staged-successor-offline-2026-11-21.json)

v473 单次实机启动中，机主确认进入系统并操作手机，体感帧率仍低。串口的普通 framebuffer 拷贝计数从 2 增至 1,638，GPU 已知图像和真实 fence 2 通过。自动 ScreenProbe 等待就绪超时，提前开放第二槽的试验未进入，缺少操作期间的实际面板换帧数据，无法量化 UI FPS 或与 v472 比较。同次启动的串口采样中 CPU、GPU 峰值分别为 60.9°C 和 52.3°C。334.92 秒后自动回到 TWRP，7 组保护窗口读回一致。后续优先在普通呈现路径采集带时间戳的显示完成和像素变化，并与光学记录对齐。 [v473 实机记录](evidence/k80-gpu-v473-staged-successor-device-2026-11-21.json)

v474 用普通合成器先后完成的两次 framebuffer 拷贝确认呈现正在推进。两份记录都须具有已完成的提交 fence、有效的 IOSurface fence 和 1125×2436 的逻辑尺寸。进入既有 12 秒手动 DSI 窗口前，继续检查 GPU 客户端发布、K80 实时显示路由、外部 TE、双缓冲映射和退出余量。在取得写锁并建立映射后再次检查余量。窗口记录 DSI 完成时间及可见 RGB 采样变化，无需 ScreenProbe 启动。ASan、UBSan、7 个 16 KiB arm64e 对象重编、1,400 个对象完整链接、UniXNU `verify` 和启动包独立读回通过。 [v474 固定构建](evidence/k80-gpu-v474-ordinary-scanout-offline-2026-11-21.json)

v474 实机在 ScreenProbe 未启动时进入 12.006 秒的普通呈现窗口，383 次 DSI 传输全部确认，共 31.90 次每秒。64 点 RGB 网格有 217 次变化，共 18.07 次每秒。382 次经过源面暂存的成功帧平均绘制耗时 7.16 ms，DSI 编程至完成平均 12.60 ms。场景为无人值守启动后的普通呈现，手动滑动的实际屏幕 FPS 和 Sheng 同场景对照仍缺证据。原扫描配置恢复，GPU 已知图像和 fence 2 通过。CPU、GPU 串口采样峰值分别为 64.8°C、51.1°C，334.87 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v474 实机记录](evidence/k80-gpu-v474-ordinary-scanout-device-2026-11-21.json)

v475 在现有显示租约内只读采集 VIG 和 QSEED3 状态，双读一致后发布。实机确认两根 VIG 各负责 720×3200，起点为 x=0 和 x=720，两者读取同一 GOP 缓冲区，行距 5760 字节。QSEED 版本均为 `0x3003`，当时缩放关闭。原有呈现窗口确认 368 次 DSI 完成和 197 次 RGB 采样变化，退出后恢复原扫描配置。GPU 已知图像和 fence 2 通过，CPU、GPU 采样峰值为 63.6°C、51.5°C。335.05 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v475 固定构建](evidence/k80-gpu-v475-vig-geometry-offline-2026-11-21.json) · [v475 实机记录](evidence/k80-gpu-v475-vig-geometry-device-2026-11-21.json)

按实测布局和固定 MiCode 提交实现 1125×2436 到 1440×3200 的 QSEED 配置计算。两根 VIG 共用水平相位步长，源图裁剪在 x=562 重叠一列，右侧从 x=562.5 开始采样。以 v475 归档中的原始寄存器为输入，ASan、UBSan 回归验证了水平采样连续性、寄存器范围、缓冲区跨度以及布局和像素格式拒绝条件。配置生成代码仍待接入有界传输与寄存器恢复流程，面板输出和缩放性能待实机验证。 [配置与测试记录](evidence/k80-vig-qseed-scanout-plan-host-2026-11-21.json) · [MiCode 固定缩放源码](https://github.com/MiCode/vendor_opensource_display-drivers/blob/3f527f3e55ef27f240507ace3181d13900c3ed7f/msm/sde/sde_hw_util.c)

v476 将 QSEED 配置接入既有手动 CTL／DSI 事务。持有显示写锁并排空继承的自刷新后，双读保存两根 VIG 的待修改寄存器。在保留的第二扫描缓冲区写入 1125×2436 色块图，提交配置和缓冲地址。确认 DSI 完成后短暂停留，以同一事务恢复原配置和原缓冲地址，再进入普通呈现。写入或传输状态不明时保留相关资源。ASan、UBSan 覆盖完整恢复、写入前拒绝、部分写入失败、正向丢失完成和无法开始恢复。7 个对象重编，1,400 个对象完整链接，UniXNU `verify` 和启动包独立读回通过。 [v476 固定构建](evidence/k80-gpu-v476-qseed-round-trip-offline-2026-11-21.json)

v476 实机进入 QSEED 正向编程，返回 `ProgramUncertain`。本次没有确认正向 DSI 完成，驱动保留两块缓冲区及映射至重启。录像未取得可验收的色块图。对照实际内核源码的主机测试确认 48 个规划偏移均通过写入地址检查。下次需记录首个写入失败或读回不符的寄存器，以及源地址、FLUSH、CTL_START 的进度。GPU 已知图像和 fence 2 通过，CPU、GPU 串口采样峰值为 60.5°C 和 49.1°C。334.78 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v476 实机记录](evidence/k80-gpu-v476-qseed-round-trip-device-2026-11-21.json)

v477 对原有提交增加首错记录。实机确认 48 次缩放寄存器写入均返回成功，VIG0 `QSEED_OP_MODE`（MDP 相对 `0x5a04`）在 CTL 提交前最先读回不符。期望值 `0xa0034401`，实际值 `0x20034401`，差值为 bit 31。此时源地址、FLUSH、CTL_START 的成功写入数为零。保留资源后自动回到 TWRP，耗时 332.83 秒，7 组保护窗口一致。已知图像和 fence 2 通过。 [v477 固定构建](evidence/k80-gpu-v477-qseed-first-fault-offline-2026-11-21.json) · [v477 实机记录](evidence/k80-gpu-v477-qseed-first-fault-device-2026-11-21.json)

v478 限定两根 VIG 的 QSEED 版本均为 `0x3003`，将 `blend_cfg` 对应的 bit 31 配置为 0。通过现有事务写入 `0x20034401` 并继续逐字读回。ASan／UBSan 确认只有两处 `QSEED_OP_MODE` 的这一位改变，原有 DSI 完成、反向切回和不确定状态保留条件继续生效。16 KiB arm64e 完整链接、UniXNU `verify`、启动包独立读回与单次试验离线准备通过。 [v478 固定构建](evidence/k80-gpu-v478-qseed-coefficient-offline-2026-11-21.json)

v478 首轮实机确认 QSEED 正向和反向 DSI 均完成，耗时 14.146 ms 和 15.022 ms，原寄存器完整读回。录像拍到四个颜色区和连续的白色中线。后续 12.000 秒仍走原普通呈现路径，记录 333 次 DSI 完成和 183 次 RGB 采样变化。机主报告曾滑动解锁，操作时刻与呈现窗口未能可靠对齐。GPU 已知图像和 fence 2 通过，CPU、GPU 串口采样峰值为 62.0°C、51.9°C。333.81 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v478 实机记录](evidence/k80-gpu-v478-qseed-coefficient-device-2026-11-21.json) · [色块图光学证据](evidence/k80-gpu-v478-qseed-chart-optical-2026-11-21.json)

机主使用同一份 v478 镜像人工复测，确认锁屏文字和解锁过渡刚开始较流畅，几秒后明显卡顿。独立启动归档记录了第二次 QSEED 正反向成功及恢复。普通呈现窗口从内核运行 126.033 秒到 138.039 秒，确认 292 次 DSI 传输。退出时读回 `0x8000003c`，即固件继承的 60-TE 自刷新配置。退出后的串口采样中 framebuffer 拷贝计数仍从 437 增至 920。该现象与短窗口结束后的显示节拍变化相符，卡顿时刻未对齐到串口，摄像头也未覆盖机主手持操作。持久化日志页沿用同一构建 ID，验收使用新会话的实时串口。GPU 已知图像和 fence 2 通过，CPU、GPU 采样峰值为 70.0°C、58.6°C。333.93 秒后自动回到 TWRP，7 组保护窗口读回一致。 [人工复测实机记录](evidence/k80-gpu-v478-manual-unlock-device-2026-11-21.json)

v479 将普通双缓冲 DSI 呈现的有界窗口延长至 36 秒，保留 1,536 次尝试上限。在验证恢复 `0x8000003c` 后，于仍持有显示租约时只读采集约一秒的 INTF、MDP 帧计数和 TE 计数。窗口、尝试上限、计数回绕、配置变化和超时的主机回归通过，9 个受影响对象重编，1,400 个对象完整链接，UniXNU `verify` 与启动包独立读回通过。 [v479 固定构建](evidence/k80-gpu-v479-long-dsi-offline-2026-11-21.json)

v479 实机在 36.001 秒内确认 969 次 DSI 传输，每秒 26.92 次，RGB 网格检测到 566 次变化。恢复 `0x8000003c` 后，同次启动的 1.001 秒只读窗口内，INTF 只增加 2 帧，MDP 增加 3 帧。`0x298` 返回组合寄存器，本版只存了整字差值，无法从该字段精确计算 TE 频率。录像能看见锁屏提示字样亮灭，反光与采样条件限制了实际 UI FPS 判定。QSEED 测试图往返和 GPU 已知图像、fence 2 通过。CPU、GPU 峰值 69.9°C、58.6°C。334.10 秒后自动回到 TWRP，7 组保护窗口读回一致。 [v479 实机记录](evidence/k80-gpu-v479-long-dsi-device-2026-11-21.json)
v481 修复了 v480 的未对齐写入异常。未缩放的逻辑图层从奇数像素开始时，使用自然对齐的 32 位写入。v481 实机确认普通合成帧使用 QSEED 并恢复原配置，36.000 秒内完成 916 次 DSI 传输和 559 次 RGB 网格变化，334.19 秒后自动回到 TWRP。七组保护窗口读回一致。 [v481 实机](evidence/k80-gpu-v481-logical-row-copy-device-2026-11-21.json)

v482 在逻辑扫描缓冲中仅复制局部图层未覆盖的像素，并通过串口按 DSI 完成时刻记录每秒的传输与 RGB 网格变化。36.000 秒内完成 911 次传输和 556 次网格变化。从主动呈现窗口起计，第 12–13 秒和第 27–28 秒没有完成传输，其余多数活跃秒完成 28–34 次。这轮没有匹配对照的动态操作，零完成区间的成因仍待确认。恢复继承的自动刷新后约一秒内，INTF 增加 2，MDP 增加 3。CPU／GPU 采样峰值 70.3°C／57.4°C，334.68 秒后自动回到 TWRP，七组保护窗口读回一致。物理屏幕 FPS 和与 Sheng 的同场景对照仍待验证。 [v482 固定构建](evidence/k80-gpu-v482-logical-partial-seed-offline-2026-11-21.json) · [逐秒实机记录](evidence/k80-gpu-v482-logical-partial-seed-device-2026-11-21.json)
v483 在同一 36 秒窗口里确认 964 次 DSI 完成和 581 次 RGB 采样变化。两段最长的完成间隔分别为 2.972 秒和 2.956 秒，呈现线程等待队列入帧分别耗时 2.944 秒和 2.929 秒，GPU 进展等待各约 13 毫秒。各间隔覆盖 v482 中已出现的两组逐秒零完成区间。这是无人操作的锁屏样本，上游停止送帧的原因和交互卡顿仍需匹配场景验证。普通 QSEED 和自动刷新恢复通过，334.93 秒后自动回到 TWRP，七组保护窗口读回一致。 [v483 实机](evidence/k80-gpu-v483-long-present-gap-device-2026-11-21.json)
v484 在源和目标的 8 字节对齐相位一致时复用现有成对写入，其他情况保留逐像素自然对齐写入。源偏移和奇数边界的主机回归通过，16 KiB arm64e 完整链接和启动包回读通过。实机 807 次 DSI 完成和 500 次 RGB 网格变化，暂存帧平均绘制为 1.69 ms，v483 为 1.98 ms。两轮缺少匹配动态工作负载，v484 的 DSI 完成率还从 26.78 降至 22.42 次／秒。继续以 v483 为比较基线。QSEED 与自动刷新恢复通过，GPU 已知图像通过，332.94 秒后自动回到 TWRP，七组保护窗口读回一致。 [v484 实机](evidence/k80-gpu-v484-logical-pixel-pairs-device-2026-11-21.json)
v485 沿用 v483 的逻辑画面和 QSEED，把有界手动呈现从 36 秒延长至 48 秒。1,536 次尝试上限、回收看门狗和恢复条件继续生效。48.001 秒内完成 1,193 次 DSI 传输和 733 次 RGB 网格变化，其中第 36 秒起的 12 秒确认 271 次传输和 164 次采样变化。逐秒记录在 12–14、27–29 和 42–44 秒三个区间内均为零完成。该节奏独立于第 48 秒的配置切回。切回后约一秒内 INTF 增加 2，MDP 增加 3。GPU 已知图像通过，334.74 秒后自动回到 TWRP，七组保护窗口读回一致。持续交互场景、物理 FPS 和 Sheng 对照仍待验证。 [v485 固定构建](evidence/k80-gpu-v485-extended-manual-scanout-offline-2026-11-21.json) · [v485 实机](evidence/k80-gpu-v485-extended-manual-scanout-device-2026-11-21.json)
v486 将同次启动标识和递增帧号写入普通合成帧的三处光学标记。标记只写入可写槽，位于 RGB 采样网格以外，退出时用备份像素恢复原画面。通过像素恢复、编解码和原生链接回归。单次实机试验的摄像头、串口和回收归档遇到宿主空间不足，存下的录像未覆盖有效测量窗口。后续只读复核确认 TWRP 和七组保护窗口一致。后续摄像头工具限制码率、录像时长和体积。物理 FPS 未取得。 [v486 固定构建](evidence/k80-gpu-v486-optical-present-markers-offline-2026-11-21.json) · [v486 归档与回收](evidence/k80-gpu-v486-optical-present-markers-device-2026-11-21.json)

v487 改为对齐的成对像素写入。固定构建单次启动后在 334.531 秒回到 TWRP，七组保护窗口一致；串口记录 48 秒内 1,251 次 DSI 完成。相机上三条标记通过同次启动标识和帧号校验，在 49.21 秒取样窗口中确认至少 169 次标记推进，DSI 帧号给出的上界是 1,247 次。范围仅覆盖本次锁屏光学标记观测，整屏 UI 和与 Sheng 同负载的 FPS 仍待验证。 [v487 实机证据](evidence/k80-gpu-v487-optical-paired-writes-device-2026-11-21.json)

v488 在首条光学标记旁显示上一完整秒的 DSI 完成数和 RGB 采样变化数。48 秒窗口记录 1,214 次确认传输，随后恢复原呈现配置。串口秒桶继续保留。测试在 334.405 秒自动回到 TWRP，七组保护窗口一致。摄像头三条标记通过同次身份校验，49.18 秒内确认 176 次标记推进，帧号给出的上界为 1,212 次；本机镜头下数字过小，整屏 UI 和 Sheng 同场景 FPS 尚待测。 [v488 精确构建](evidence/k80-gpu-v488-present-rate-overlay-offline-2026-11-21.json) · [v488 串口、光学与回收](evidence/k80-gpu-v488-present-rate-overlay-device-2026-11-21.json)

v489 将数字高度由 20 提到 60 逻辑像素，移至第一条标记下方并避开 RGB 采样行。新字号像素写入、恢复及原三条标记的编码回归已通过，16 KiB arm64e 链接、UniXNU verify 与启动包回读通过。镜头下可读性和呈现开销仍待对应构建实机确认。 [v489 固定构建](evidence/k80-gpu-v489-readable-present-rate-offline-2026-11-21.json)

v489 单次实机启动在 48 秒内确认 1,222 次 DSI 完成，随后恢复原呈现配置，333.442 秒后自动回到 TWRP，七组保护窗口一致。摄像头取得 600 个有效三标记样本，49.88 秒内直接看到 259 次标记推进；放大的数字区域已经可见，亮部过曝，逐字读数仍未通过串口对照。 [v489 实机证据](evidence/k80-gpu-v489-readable-present-rate-device-2026-11-21.json)

v490 让逻辑尺寸路径在原 GPU 读取租约内直接从源面绘制，省掉一遍 CPU 暂存复制，仍由 QSEED 缩放。普通软件缩放用途保留暂存。主机执行实际分支和租约释放、录制例外、奇数像素和光学编码回归，16 KiB arm64e 链接、启动包回读和单次启动归档核验通过。实机需要分开看 CPU 绘制、省下的暂存和提交重叠变化。 [v490 固定构建](evidence/k80-gpu-v490-logical-direct-source-offline-2026-11-21.json)

v490 实机把 48 秒窗口内暂存次数从 v489 的 1,221 次降至零。含暂存的平均绘制耗时从 1.93 降到 1.14 ms，相邻完成帧之间的 GPU 进展等待从 8.64 升到 9.28 ms；DSI 完成从 1,222 增至 1,240 次。两次均为无人操作锁屏，整屏 UI 的帧率收益仍待同场景验证。v490 已知图像与 fence 通过，333.975 秒后自动回到 TWRP，七组保护窗口一致。串口后处理修正了无应用快照时把空值当字典读取的异常，仍拒绝无绑定会话的非零原生请求。 [v490 实机与阶段对照](evidence/k80-gpu-v490-logical-direct-source-device-2026-11-21.json)

v491 在逻辑画面写完且源面 GPU 读取租约已释放后，于 RGB 采样、浮层绘制和 DSI 编程前开放一个后继槽。原队首仍在确认传输后退役，过期和状态不明确时关闭新入队。实际分支、单槽唤醒、录制例外、像素回归、16 KiB arm64e 链接及整包读回通过。实机仍需核对 GPU 进展等待与 DSI 完成率。 [v491 固定构建](evidence/k80-gpu-v491-direct-source-successor-offline-2026-11-21.json)

v491 单次实机 48 秒内确认 1,208 次 DSI 完成。与 v490 的 1,240 次相比，GPU 进展等待由 9.28 增至 9.75 ms，实际绘制时长约 1.15 ms。两轮锁屏画面没有逐帧配对，本轮未观察到提前开放后继槽带来的收益，后续对照保留 v490 基线。已知图像和 fence 通过，333.735 秒后自动回到 TWRP，七组保护窗口一致。 [v491 实机对照](evidence/k80-gpu-v491-direct-source-successor-device-2026-11-21.json)

v492 在 v490 基线上测试把确认过活跃呈现期间的保留 IOSurface 清零交回现有后台流程，普通呈现仍同步清零。原缓存归还路径继续安排 40 ms 延后清理，未清零的缓冲在复用前仍同步清零并回写缓存。主机用实际呈现分支和缓存逻辑验证了延后、后台清理和复用；16 KiB arm64e、UniXNU verify、整包读回和单次启动归档核验通过。清零开销可能转移给申请方，实机必须同时核对 GPU 等待和 DSI 完成。 [v492 固定构建](evidence/k80-gpu-v492-deferred-kept-clear-offline-2026-11-21.json)

v492 实机确认呈现线程的同步清理从每帧约 0.70 ms 降为零。同类锁屏窗口内，GPU 进展等待从 9.28 增至 11.71 ms，DSI 完成数从 1,240 降到 1,123。应用申请方和后台线程的清零耗时未单独测量，两次画面也未逐帧配对，因此只记录观察结果，后续保留 v490。已知图像和 fence 通过，333.860 秒后自动回到 TWRP，七组保护窗口一致。 [v492 实机对照](evidence/k80-gpu-v492-deferred-kept-clear-device-2026-11-21.json)

v493 沿用 v490 的手动传输，将编程至 FLUSH 锁存、CTL 完成和 DSI 完成三个硬件观察点分开累计，并记录 DSI 完成至缓冲退役的时间。前三段共享起点，读取时分别比较。主机校验串口字段只在同一完成总体内发布，旧归档兼容，9 个受影响对象的实际 arm64e 构建和完整启动包读回通过。寄存器、查询间隔和恢复顺序保持源配置，等待各段的实机数据。 [v493 固定构建](evidence/k80-gpu-v493-manual-link-timing-offline-2026-11-21.json)

v493 实机在 48.001 秒锁屏窗口内完成 1,120 次 DSI 传输及 682 次 RGB 网格变化，分别为 23.33 次和 14.21 次每秒。显示编程至 FLUSH 锁存平均 95.30 µs，至 CTL 完成 12.418 ms，至 DSI 完成 12.416 ms。DSI 完成后至缓冲退役平均 79.04 µs。三段编程计时共享起点；现有数据无法继续拆分等待 TE 和实际链路传输。重新按本轮录像校准三处光学标记后，在 48.376 秒内确认至少 166 次标记推进。该下界只覆盖锁屏标记，整屏 UI 和 Sheng 同场景 FPS 待测。已知图像与 fence 通过，333.516 秒后自动回到 TWRP，七组保护窗口读回一致。 [v493 实机记录](evidence/k80-gpu-v493-manual-link-timing-device-2026-11-21.json)

v494 缓存已确认呈现的逻辑缓冲 RGB 签名，省去下一帧对可见缓冲的 64 点读取。只有 DSI 传输成功才更新，失败和改走普通呈现时维持原有计数条件。主机回归覆盖首帧、零签名、失败重试、普通缓冲及会话重置。8 个 arm64e 对象重编，链接 1,400 个对象，UniXNU verify、启动包读回和单次启动归档核验通过。真实显示完成率和 CPU 耗时仍待设备复测。 [v494 固定构建](evidence/k80-gpu-v494-confirmed-rgb-offline-2026-11-21.json)

v494 单次实机在 48.001 秒锁屏窗口内确认 1,172 次 DSI 传输和 714 次 RGB 网格变化，分别为每秒 24.42 和 14.87 次。相比 v493 增加 52 次传输，平均直接绘制由 1.436 ms 降至 1.168 ms。显示编程至 DSI 完成平均 12.269 ms，完成至退役 79.61 µs。两轮锁屏内容未逐帧配对，且绘制计时不包围所移除的 RGB 读取，耗时差异不能归因于该修改。相机以三处标记确认至少 82 次推进，位置和读出率与 v493 不同。整屏滑动与 Sheng 同场景 FPS 待测。已知图像和 fence 通过，335.314 秒后自动回到 TWRP，七组保护窗口读回一致。 [v494 实机与光学记录](evidence/k80-gpu-v494-confirmed-rgb-device-2026-11-21.json)

v495 将光学标记和数字浮层原本交替的显存读写改成逐行先备份、再连续写入，并复用同一字形块的颜色。主机使用 v494 原实现对照，验证 15 组帧号和浮层模式的整帧像素完全一致，原始像素与退出恢复一致。8 个 arm64e 对象重编，链接 1,400 个对象，UniXNU verify、启动包回读与单次启动归档核验通过。真机仍需比较绘制就绪至 DSI 编程的阶段耗时。 [v495 固定构建](evidence/k80-gpu-v495-contiguous-optical-rows-offline-2026-11-21.json)

v495 实机在 48.002 秒锁屏窗口确认 1,220 次 DSI 传输，平均 25.42 次每秒，RGB 网格观测为 15.33 次变化每秒。有一次编程前 ArmFailed，未留下资源占用。绘制就绪至显示编程的平均时间由 v494 的 5.90 ms 降至 3.52 ms，编程至退役平均 12.59 ms。两轮内容未逐帧配对；相机确认至少 95 次光学标记推进，整屏交互和 Sheng 同负载 FPS 待测。已知图像和 fence 通过，334.87 秒后自动回到 TWRP，七组保护窗口读回一致。 [v495 实机记录](evidence/k80-gpu-v495-contiguous-optical-rows-device-2026-11-21.json)

v496 在已校验的逻辑图层重建完整目标时跳过该可写槽旧浮层回填。局部绘制仍从已确认缓冲补齐未覆盖像素，差分统计使用原还原路径。主机回归覆盖整层、局部、奇数坐标、差分和标记状态，8 个 arm64e 对象重编，完整链接、启动包回读和单次启动归档核验通过。实机待验证。 [v496 固定构建](evidence/k80-gpu-v496-discard-replaced-overlay-offline-2026-11-21.json)

v496 实机在 48.001 秒锁屏窗口确认 1,214 次 DSI 完成，平均 25.29 次每秒，v495 为 25.42 次每秒。直接绘制平均耗时从 1.147 ms 降至 0.970 ms。两轮内容未逐帧配对，传输仍未呈现增益。相机严格三条标记确认至少 67 次推进；两条标记证据只在三条证据锚定的时间区间内计入，补回后至少 191 次。用相同规则回放 v493、v494、v495，三标记原结果保持一致。光学下界仅覆盖锁屏标记，整屏 UI 和 Sheng 同负载仍待测。已知图像和 fence 通过，335.23 秒后自动回到 TWRP，七组保护窗口读回一致。 [v496 实机记录](evidence/k80-gpu-v496-discard-replaced-overlay-device-2026-11-21.json)

v497 修复普通显示路径的 ScreenProbe 计划发布。v474 切换至普通呈现后沿用了只读 sysctl、应用和启动器，板级路径却没有为该 sysctl 发布计划，v496 串口显示启动器一直等待。v497 复用既有计划结构，提前 10 秒一次性发布，等待期间核对生产者发布状态，开始前重新检查时间余量和普通帧；前台启动仍遵守原系统服务。主机验证正常读回、错过窗口、重复发布、生产者关闭与不可前进的时钟。完成 8 个 16 KiB arm64e 对象重编、1,400 对象链接、启动包读回和单次启动归档核验。 [v497 固定构建](evidence/k80-gpu-v497-ordinary-probe-plan-offline-2026-11-21.json)

v497 实机首次在普通呈现路线确认同次 ScreenProbe 计划已送达。启动器请求前台时，服务和底层应用错误域均返回代码 4。串口的 `0x24` 是启动器状态 35 加一后的编码，属于通用拒绝；应用没有执行，系统未给出可确认的锁定原因。普通锁屏窗口完整确认 1,186 次 DSI 传输，GPU 已知图像和 fence 通过。334.53 秒后自动回到 TWRP，七组保护窗口读回一致。没有取得同场景应用帧率。 [v497 实机记录](evidence/k80-gpu-v497-ordinary-probe-plan-device-2026-11-21.json)

v498 根据 K80 固定 MiCode 已核对的命令模式 MDP busy 位，在现有手动 DSI 轮询中只读记录首次观察到忙碌的时间。统计仅关联已经确认且恢复成功的一次显示会话，保存有效、未观测和读取失败数量。主机回归验证首次忙碌、未看见忙碌及诊断读取失败时，传输完成和缓冲退役规则一致。8 个 arm64e 对象重编，完整链接、启动包读回和单次启动归档核验通过。忙碌位是轮询观测，具体覆盖多少物理链路时长仍由实机约束。 [v498 固定构建与 MiCode 输入](evidence/k80-gpu-v498-dsi-busy-timing-offline-2026-11-21.json)

v498 实机对 1,145 次已确认的手动 DSI 传输全部取得 MDP busy 读数，诊断读取无失败。编程至首次观察到忙碌平均 4.773 ms，首次观察到忙碌至 DSI 完成平均 7.697 ms，两段总和逐项对应同次会话的 12.470 ms。完成至退役约 79.81 µs。忙碌位只提供轮询观察时刻，TE 边沿及链路首个符号仍无直接证据。本轮锁屏传输平均 23.85 次每秒，ScreenProbe 收到计划后仍遭前台拒绝。已知图像及 fence 通过，332.90 秒后自动回到 TWRP，七组保护窗口一致。 [v498 实机记录](evidence/k80-gpu-v498-dsi-busy-timing-device-2026-11-21.json)

v499 对齐 MiCode 在 `0x298` 读取的 TE 高 16 位帧计数。开始编程前取基线，在首次观察到 DSI MDP busy 后及确认完成时取样。相同的成功忙碌总体分为计数在 busy 采样附近已推进、随后推进、两次均未推进、跳步或回退、读取不可用。读数只用于归档，写入、确认和退役条件继续由原路径执行。主机回归覆盖回绕、缺失、跳步及串口归属；8 个 arm64e 对象重编、全量链接、包回读及单次启动归档核验通过。 [v499 构建与源码依据](evidence/k80-gpu-v499-dsi-te-phase-offline-2026-11-21.json)

v499 实机确认 1,144 次 DSI 完成，其中 555 次在 busy 附近的读数已见 TE 帧计数推进，589 次为跳步、回退或次序不明的合并类别，读取无失败。编程至首次观察到 busy 平均 4.835 ms，随后至 DSI 完成平均 7.700 ms。两段约 3 秒的锁屏停顿中，呈现线程各约 2.95 秒在等队列入帧。恢复原自刷新后约一秒，INTF 和 MDP 计数分别增加 2 和 3。两项都未与机主操作时的卡顿起点对齐。GPU 已知图像和 fence 通过，334.82 秒后自动回到 TWRP，七组保护窗口一致。修复后的光学比较测试夹具同时通过历史及当前双 ABI 清单，当前清单缺少逐帧日志时按预期拒绝。 [v499 实机与回归](evidence/k80-gpu-v499-dsi-te-phase-device-2026-11-21.json)

v500 在自刷新恢复后的同一个 1.001 秒窗口记录到 10 次已完成 framebuffer 拷贝、2 次 INTF 计数推进及 3 次 MDP 计数推进。手动滑动期间，48 秒手动窗口确认 476 次 DSI 完成。机主报告，带叠层时动画已经有卡顿，数字和方块消失后明显加重。恢复代码先送出无叠层画面，再写回继承的自刷新配置，所以目视消失属于恢复过程，不能给出寄存器切换的精确时点。TE 高半字读数异常，仅保留原值。GPU 已知图像与 fence 通过，333.54 秒后自动回到 TWRP，七组保护窗口一致。 [v500 实机与人工观察](evidence/k80-gpu-v500-post-refresh-copies-device-2026-11-21.json)

v501 在同一手动窗口的最后 12 秒停止绘制叠层。可写槽恢复旧叠层覆盖的像素后继续走相同的手动 DSI 事务，只有确认完成的帧计入无叠层观察。串口记录预定时刻、首张无叠层帧的完成时刻和此前传输数。恢复仍核对扫描地址及原自刷新配置。主机回归覆盖像素复原、确认地址约束、串口时序和现有逻辑源路径；8 个 arm64e 对象重编，1,400 对象完整链接，启动包回读及独立单次启动归档核验通过。 [v501 固定构建](evidence/k80-gpu-v501-overlay-cutover-offline-2026-11-21.json)

v501 实机在带叠层阶段累计确认 419 次手动 DSI 完成；首张无叠层画面在预定时点后 20.56 ms 完成，其后手动模式持续 11.98 秒，累计确认 126 次无叠层传输。机主报告叠层消失后逐渐变卡，两条操作消息的主机接收时间间隔约 20.6 秒。无叠层的 11 个完整秒内 DSI 完成率为 11.00 次每秒，移除前 12 个完整秒为 6.50 次每秒。两段的手势内容未逐帧配对。恢复继承自刷新后约 1 秒内有 17 次 framebuffer 拷贝完成，INTF 和 MDP 计数再次分别增加 2、3。掉速集中在恢复之后，现有窗口仍同时改变了扫描布局和自刷新配置。已知图像、fence 和温度记录通过，333.66 秒后自动回到 TWRP，七组保护窗口一致。整屏实际 FPS 与 Sheng 同场景对照待测。 [v501 实机与人工观察](evidence/k80-gpu-v501-overlay-cutover-device-2026-11-21.json)

机主补交的 v501 操作录像中，中央条带的 8 个帧编号与同次串口分秒计数相符。叠层约在录像 37.3 秒消失，手指继续按住状态栏左侧下拉；约 47 秒打开控制中心，约 53 秒回到左侧下拉。跨手势的观感不能用作同负载帧率差值。录像文件是播放器回放录屏，容器帧率不能作为手机实际呈现帧率。 [v501 机主录像对照](evidence/k80-gpu-v501-owner-recording-2026-11-21.json)

v502 将已验证的手动双缓冲所有者窗口由 48 秒延长至最多 72 秒，保留 1,536 次尝试上限、退出余量和恢复顺序。每秒计数同时扩到 73 槽，记录最后一笔在途传输。主机回归覆盖时间与尝试上限、最后一个计数槽以及跨阶段恢复验证；完成 9 个 arm64e 对象重编、1,400 对象完整链接、启动包独立读回和单次启动归档核验。候选待真机验证。 [v502 固定构建](evidence/k80-gpu-v502-extended-manual-owner-offline-2026-11-21.json)

v502 实机在普通呈现和板级资源核对通过后进入 `plan_eligible`，但计划没有发布。显示状态为 `producer_deadline`，手动传输尝试数为零。72 秒候选的时序上限尚未实机覆盖。GPU 已知图像与 fence 通过，333.60 秒后自动回到 TWRP，七组保护窗口一致。 [v502 实机结果](evidence/k80-gpu-v502-extended-manual-owner-device-2026-11-21.json)

v503 将软件节拍选择改为读取受限的手动呈现截止时间，避免尝试获取写锁失败时再次等待软件节拍。提交和缓冲区归还仍在原写锁内确认。主机回归覆盖截止时间及恢复后软件节拍，完成独立构建与打包回读。 [v503 固定构建](evidence/k80-gpu-v503-manual-pace-hint-offline-2026-11-21.json)

v504 在 GPU 生产者、普通画面和板级资源均通过后独立计算显示启动预算。如果预算能覆盖完整的手动呈现与恢复，但余量小于 ScreenProbe 的 10 秒提前通知，普通呈现立即进入原有装配路径。若连完整预算都不足，则保留原拒绝行为。输出对照、主机边界回归、原生完整链接、独立包回读和单次启动归档核验通过。 [v504 固定构建](evidence/k80-gpu-v504-ordinary-deadline-offline-2026-11-21.json)

v504 实机通过原有的提前通知路径，在 60.139 秒内确认 1,536 次手动 DSI 传输并触及尝试上限，随后恢复自刷新。摄像头以三条标记约束两条标记样本后，在 58.152 秒跨度确认至少 279 次标记推进；这是锁屏窗口的可见帧下界。同一轮没有触发紧预算下的直接启动分支。已知图像与 fence 通过，333.97 秒后自动回到 TWRP，七组保护窗口一致。 [v504 实机及光学记录](evidence/k80-gpu-v504-ordinary-deadline-device-2026-11-21.json)

v505 在恢复原尺寸前缓存两条横向插值行，每个逻辑源像素只读取一次。带叠层和无叠层的主机回归均逐像素核对 4,608,000 个输出像素一致，源像素读取由 18,432,000 次降至 2,740,500 次。完整原生构建和包回读通过，实际恢复耗时仍待真机对照。 [v505 固定构建](evidence/k80-gpu-v505-restore-cached-rows-offline-2026-11-21.json)

v505 实机完成 1,536 次手动 DSI 传输，零拒绝，达到上限后恢复原显示状态。手动窗口结束至自刷新后采样开始的间隔从 v504 的 1,847.249 ms 缩至 444.280 ms，下降约 76%。该间隔包含像素恢复、复原扫描配置、DSI 确认与进入采样的开销。恢复后的约一秒内，INTF 和 MDP 计数仍各增加 2 和 3。GPU 已知图像和 fence 通过，333.63 秒后自动回到 TWRP，七组保护窗口一致。 [v505 实机与对照](evidence/k80-gpu-v505-restore-cached-rows-device-2026-11-21.json)

v506 将独立 v503 的手动呈现节拍选择接入 v505。呈现线程读取会话截止时间决定是否需要软件节拍；提交、显示锁及缓冲区所有权判据仍由原事务执行。重跑普通节拍恢复、双缓冲叠层清理、GPU 源表面租约和恢复像素回归，完成原生内核构建和启动包独立回读。 [v506 固定构建](evidence/k80-gpu-v506-manual-pace-hint-offline-2026-11-21.json)

v506 的 30 条正常串口记录确认显示窗口已获准进入，尾部缺少显示终态和恢复后计数，无法比较 v503 节拍改动的效果。独立离线回放确认 GPU 已知图像和 fence 2 通过，333.65 秒后自动回到 TWRP，七组保护窗口一致。 [v506 部分实机证据](evidence/k80-gpu-v506-manual-pace-hint-partial-device-2026-11-22.json)

v507 给空闲诊断串口保留最后两条正常进度，在显示终态可读且恢复采样可用后发出。缺少终态时在内核 uptime 250 秒放行，沿用既有 Pending 传输契约，帧数、GPU gate 和独立看门狗维持原边界。主机回归、16 KiB arm64e 完整链接及启动包回读通过。 [v507 离线构建](evidence/k80-gpu-v507-cdc-display-tail-offline-2026-11-22.json)

v507 的两条串口尾帧均包含显示终态和恢复后的采样数据。手动窗口完成 1,536 次 DSI 传输，零拒绝，平均 25.22 次/秒。叠层移除后，手动窗口在 0.903 秒内完成 27 次传输。恢复原生自刷新后约一秒内，INTF 和 MDP 计数各增加 2，呈现侧记录 3 次拷贝。v505 在未配对的锁屏负载下为 25.45 次/秒，无法据此确认节拍选择带来的改善。ScreenProbe 前台启动被拒绝，摄像头画面未能读出足够的叠层标记，整屏 UI 帧率与卡顿根因仍待验证。已知图像和 fence 2 通过，333.40 秒后自动回到 TWRP，七组保护窗口一致。TSENS 的 CPU 和 GPU 峰值分别为 64.8°C 和 53.9°C。 [v507 实机证据](evidence/k80-gpu-v507-cdc-display-tail-device-2026-11-22.json)

v507 原录像重新校准采样坐标后，按同一启动标签及 CRC 通过 372 个三带样本，其间另有 148 个经过同号前后锚点校验的双带样本。在 58.85 秒内直接看到至少 171 次显示标记推进，首尾帧号差给出至多 1,476 次。录像看到了同次启动的实体屏幕更新，整屏动态 UI 帧率仍需同场景测量。 [v507 光学校准结果](evidence/k80-gpu-v507-optical-recalibration-2026-11-22.json)

v508 在原生扫描布局恢复后保持相同静态画面，同时持有显示写锁和两块扫描缓冲。继承的 `0x8000003c` 模式在 1.001 秒内使 INTF／MDP 计数增加 2／3，切至 `0x80000002` 后在 1.001 秒内分别增加 60／60，复原后再次为 2／2。两个连续串口进度包给出相同结果。这个单次启动对照确认，自刷新设置足以让同一布局下的控制器刷新活动骤降。动态 UI 帧率、撕裂和与 Sheng 的同场景结果仍待验证。GPU 已知图像和 fence 2 通过，335.61 秒后自动回到 TWRP，七组保护窗口一致。 [v508 固定构建](evidence/k80-gpu-v508-native-cadence-pair-offline-2026-11-22.json) · [v508 实机证据](evidence/k80-gpu-v508-native-cadence-pair-device-2026-11-22.json)

v509 复用 `K80SH265` 的全屏取样和 CRC 分片，在显示恢复后的采样已完成时提出一次截屏请求。下一次普通呈现持有写锁并完成拷贝后，从已核对范围的原生 GOP 读取 48×104 BGRX 缩略图。手动扫描窗口、传输状态不明和缺少完成记录均不取图。主机用七个实际格式分片重建 PNG，验证了与 FT370 数据交错的归档，以及迟到请求在内核运行 250 秒时放行。16 KiB arm64e 完整链接、包回读和单次运行归档核验已通过。 [v509 固定构建](evidence/k80-gpu-v509-restored-serial-shot-offline-2026-11-22.json)

v509 从七个实机 CDC 分片重建锁屏图像，整图 CRC 正确。恢复后采样结束时拷贝计数为 1869，截屏来自下一次完成拷贝 1870。同次启动再次观测到继承自刷新 2／3 与 2-TE 60／60 的 INTF／MDP 差异。已知图像和 fence 2 通过，334.41 秒后自动回到 TWRP，七组保护窗口一致。截屏记录帧缓冲内容，当前仍需要带动态画面的持续面板观测。 [v509 串口截屏](evidence/images/k80-v509-serial-lockscreen-2026-11-22.png) · [v509 实机证据](evidence/k80-gpu-v509-restored-serial-shot-device-2026-11-22.json)

v510 在第一帧手动传输完成且两路 VIG 指向同一已确认缓冲后启用 2-TE，并实测 TE 写入窗口。其后的合成帧复用 v437 的 VIG 翻页及确认路径，只有真实完成才交换缓冲所有权。正常退出时先停 2-TE，再以手动路径恢复 QSEED 和原生缓冲。设备时钟、扫描资源和保护配置沿用 v509。主机回归覆盖切换、TE 写入窗口、写前拒绝、写后失败和恢复失败，16 KiB arm64e 重编 8 个对象，完整链接 1400 个对象，启动包通过独立回读。 [v510 固定构建](evidence/k80-gpu-v510-dynamic-two-te-offline-2026-11-22.json)

v510 实机进入 2-TE 后未取得安全 TE 写入窗口，退出 2-TE 成功，动态翻页次数为零。普通手动呈现在 65.28 秒内完成 1,536 次 DSI 传输，零拒绝。恢复原生布局后，静态对照再次得到继承模式下 2／3、2-TE 下 60／60 的 INTF／MDP 增量。摄像头用与 v507 相同的坐标确认实体屏幕标记推进，59.79 秒内至少看到 277 次，首尾帧号差为 1,464。已知图像、fence 2 和串口截屏均通过，334.63 秒后自动回到 TWRP，七组保护窗口一致。 [v510 实机证据](evidence/k80-gpu-v510-dynamic-two-te-device-2026-11-22.json)

v511 按 v437 已实机验证的先后顺序，在继承模式测 TE 写入窗口，并在切入 2-TE 前重新读取 TE 初始行。标定缺失或初始行发生变化时继续使用手动呈现，所有权、恢复步骤及超时保持 v510 的约束。真实编译输入上的主机回归验证了匹配标定、失配时无写入以及恢复，完整原生链接、启动包回读和单次试验归档核验通过。 [v511 固定构建](evidence/k80-gpu-v511-inherited-te-window-offline-2026-11-22.json)

v511 取得 2,060 行的 TE 写入窗口，真实确认 461 次 2-TE 翻页，12 次在写入前拒绝，最后一笔写入后无法确认。驱动停止后续翻页并保留缓冲，334.82 秒后自动回到 TWRP，七组保护窗口一致。录像从已确认的 2-TE 区间读到设备帧号 9 至 457，在 20.52 秒内至少直接看到 55 次标记推进。两段最长停顿分别有 2.945 和 2.943 秒等待合成队列，属于这次锁屏负载中的无新任务区间。未确认传输的细分原因待抓取。 [v511 实机证据](evidence/k80-gpu-v511-inherited-te-window-device-2026-11-22.json)

在各自锁屏测量开始后的第 6 至 16 秒，v509 手动路径完成 310 次 DSI 传输，v510 的手动回退路径完成 302 次，v511 的 2-TE 路径完成 303 次。三个区间每秒均有传输，但各轮的画面与合成任务未经逐帧配对，现有结果未显示 2-TE 提高锁屏的换帧速率。 [v511 锁屏区间对照](evidence/k80-gpu-v511-inherited-te-window-device-2026-11-22.json)

v512 在同一所有者首次保留失败传输时，归档原有 DSI 控制器观测的详细失败原因、轮询间隔、已见事件和帧计数差。字段与同次最后一笔未确认传输绑定。原生链接、包读回及独立单次试验归档核验通过。 [v512 固定构建](evidence/k80-gpu-v512-two-te-fault-offline-2026-11-22.json)

v512 实机确认 151 次 2-TE 翻页，8 次在写入前拒绝。第 161 次总尝试中，DSI Done 已置位，已有 FLUSH 与写指针推进证据，Auto Refresh 仍报忙，驱动因此保留缓冲并停止翻页。该细分原因来自 v512，v511 只记录了观察丢失。GPU 已知图像及 fence 2 通过，334.92 秒后自动回到 TWRP，七组保护窗口一致。 [v512 实机证据](evidence/k80-gpu-v512-two-te-fault-device-2026-11-22.json)

v513 仅在已校准的 2-TE 翻页中处理上述早到的 DSI Done。驱动在原轮询和超时预算内只读等待 Auto Refresh 与 DSI MDP 空闲，等待期间不确认中断，继续保有两块缓冲。最终仍要求一次帧计数推进、两路 VIG 地址正确及完成确认。主机回归覆盖正常空闲、持续忙、额外的帧推进、Done 状态丢失和未标定路径。16 KiB arm64e 完整链接、包回读及单次试验归档离线核验通过。 [v513 固定构建](evidence/k80-gpu-v513-two-te-idle-confirmation-offline-2026-11-22.json)

普通锁屏呈现继续以 v509 为实机对照。v509 手动路径完成 1,536 次 DSI 传输。v513 确认 410 次动态 2-TE 翻页后，最后一笔的硬件帧计数推进了两次，无法在原有单帧条件下确认缓冲所有权，驱动保留缓冲并停止后续翻页。这次启动的 GPU 已知图像和 fence 2 通过，随后在 333.64 秒自动回到 TWRP，七组保护窗口一致。已通过的 GPU 测试只覆盖初始任务，锁屏时钟的色偏和卡顿原因仍需按同一时刻的日志确认。 [v509 基线](evidence/k80-gpu-v509-restored-serial-shot-device-2026-11-22.json) · [v513 实机证据](evidence/k80-gpu-v513-two-te-idle-confirmation-device-2026-11-22.json)

v514 的已知图像试验仅用 RAM 中的 40 页覆盖引入旧 Metal 测试场景。相机记录的实体屏幕上，绿／品红棋盘格的 16 个取样均匹配。串口独立核验了内核 GPU 已知任务的 fence 2，另在显示账本中确认了测试表面的访问 fence 698 和拷贝完成。原日志选择器采到 backboardd 的标准错误，主机因进程身份不一致拒绝关联 Metal 日志。v516 已将两个日志选择器对齐到同一测试进程，并完成 16 KiB arm64e 构建、链接与包验证，实机串口已将两者配对到 PID 10。设备发布的 6,334 字节日志中只传回前 3,735 字节，末段的 8 个普通进度包各容纳 111 字节日志，完整 Metal 测试及客户端生命周期验收仍待补齐。相机在录像第 38 秒取得 16／16 格正确的绿／品红图案。 [v516 实机证据](evidence/k80-gpu-v516-known-metal-journal-device-2026-11-22.json) [v514 实机观察](evidence/k80-gpu-v514-known-metal-read-overlay-device-2026-11-22.json) · [v516 固定构建](evidence/k80-gpu-v516-known-metal-journal-offline-2026-11-22.json)

v515 将动态 2-TE 的完成状态轮询间隔固定为 500 µs，沿用已有的空闲条件、100 次轮询上限、单帧推进要求和失败时的缓冲保留。实际链接的窗口为 72 秒、最多 1,536 次尝试，已纠正旧清单中的 48 秒。单次实机确认 1,477 次动态 2-TE 翻页，58 次在写入前拒绝，达到尝试上限后正常恢复。同一静态画面下，继承配置的 INTF／MDP 一秒推进 2／3，2-TE 配置推进 59／60。录像在 58.85 秒内确认至少 290 次标记推进。333.41 秒后自动回到 TWRP，七组保护窗口一致。 [v515 核验构建](evidence/k80-gpu-v515-two-te-bounded-poll-72s-offline-2026-11-22.json) · [v515 实机记录](evidence/k80-gpu-v515-two-te-bounded-poll-device-2026-11-22.json)

v517 在 Metal 日志仍有未传字节时暂缓重复的详细显示统计。主机用 v516 实际进度包尺寸回放，旧路径传出 3,735 字节，新路径传完 6,334 字节，随后继续发送显示统计。实机收到同一 PID 的完整日志，16 条渲染命令的像素检查、120 次已知表面呈现和客户端退出验证均通过，相机棋盘格 16／16 格匹配。同轮锁屏显示在第 129 次传输后卡住。控制器帧计数推进两帧，驱动保留两块缓冲并停止翻页。机主同期报告时钟偏红，缺少该时点的实时 GPU 完成记录。333.53 秒后自动回到 TWRP，七组保护窗口一致。 [v517 实机记录](evidence/k80-gpu-v517-known-metal-journal-budget-device-2026-11-22.json)

v518 把 v515 的 500 µs 完成轮询合入 v517，保留同一 Metal 测试程序和只读 RAM 根覆盖。显示实现与 v515 的两个源文件逐字节一致，重新构建并通过完成窗口、超时、所有权不明和启动包核验。 [v518 核验构建](evidence/k80-gpu-v518-metal-two-te-bounded-poll-offline-2026-11-22.json)

v518 实机收齐 6,334 字节 Metal 日志，确认 16 条固定命令、已知表面和客户端退出。动态 2-TE 完成 1,503 次翻页，32 次在写入前拒绝，随后正常恢复。串口缺少持续呈现摘要，独立校验通过已编码的翻页计数和恢复状态，整屏实际帧率仍未测。机主能解锁并报告 Dock 全透明、缺少背景模糊。v518 使用 v293 测试根视图，Metal 客户端名单仅包含测试进程，且缺少 v297 验证过的四项 CoreAnimation 材质兼容设置。该差异已与两份文件系统清单核对。333.42 秒后回到 TWRP，七组保护窗口一致。 [v518 实机及根策略对照](evidence/k80-gpu-v518-metal-two-te-bounded-poll-device-2026-11-22.json)

v519 采用 v515 已核验的 v297 派生桌面根视图，客户端名单包含 backboardd 和 ScreenProbe，保留四项材质设置并使用同一 2-TE 完成轮询。串口在前段为桌面日志留空间，最后六个进度包给显示统计优先权。主机回归、16 KiB arm64e 完整链接和离线包验证通过。 [v519 固定构建](evidence/k80-gpu-v519-desktop-material-cdc-offline-2026-11-22.json)

v519 实机确认 1,483 次动态 2-TE 翻页，52 次在写入前拒绝，达到尝试上限后正常恢复。机主确认锁屏时钟恢复纯白，解锁后 Dock 恢复背景模糊。串口中有 15 条同时匹配 backboardd 日志作者和原生客户端身份的记录。接收 7,635 字节日志，其中 3,880 字节通过已发布前缀 CRC，后续收到的完整计数行报告 1,458 次离屏模糊操作完成，第二份统计未收齐。相机在 59.29 秒内确认至少 253 次屏幕标记推进，尚无同场景整屏 FPS。333.46 秒后自动回到 TWRP，七组保护窗口一致。 [v519 实机记录](evidence/k80-gpu-v519-desktop-material-cdc-device-2026-11-22.json)

v520 在已校准的 2-TE 路径中，于首次源地址写入前重新记录经过 TE 周期核对的帧计数。遇到干净的周期边界变化时，复用准备好的缓冲进行一次有界重试。只有 DPU 自刷新和 DSI 命令引擎均空闲才退役，写入后状态不明继续保留资源。主机回归覆盖基准重读、重复周期变化、IRQ 错误、DSI 忙和写入后额外推进。16 KiB arm64e 完整链接及启动包核验通过。 [v520 固定构建](evidence/k80-gpu-v520-two-te-arm-epoch-offline-2026-11-22.json)

v520 实机完成 1,520 次动态 2-TE 翻页，15 次在写入前拒绝，达到尝试上限后正常恢复。在各自试验开始后的第 6 至 16 秒，v519 与 v520 分别完成 300／306 次 DSI 传输和 185／193 次 RGB 网格变化。两轮负载未逐帧对齐。v520 相机在 57.55 秒内确认至少 225 次标记推进，无法据此确认可见帧率改善。GPU 已知任务通过，333.71 秒后回到 TWRP，七组保护窗口一致。 [v520 实机记录](evidence/k80-gpu-v520-two-te-arm-epoch-device-2026-11-22.json)

v521 把双缓冲会话延长至 96 秒／3,072 次尝试，并把光学标记限制在 60 秒或第 2,047 个标记，以先到者为准。真机只完成 40 次传输。第 41 次发生两帧推进，显示驱动停止翻页并保留缓冲，机主看到白色时钟停在锁屏上。已知 GPU 任务及 fence 通过，未取得故障时刻的实时 GPU 渲染状态。335.60 秒后自动回到 TWRP，七组保护窗口一致。 [v521 构建](evidence/k80-gpu-v521-two-te-long-owner-offline-2026-11-22.json) · [v521 实机记录](evidence/k80-gpu-v521-two-te-long-owner-device-2026-11-22.json)

v522 普通呈现沿用 v509 已验证的逐帧手动触发方式，并保留 v521 的长窗口、双缓冲和正常恢复路径。每次源地址切换由受检查的手动 START 提交，只有显示控制器及 DSI 都完成且源地址读回一致时才退役。自主 2-TE 动态翻页作为明确选择的调试路径。手动双缓冲回归、整包验证和单次启动归档检查通过。 [v522 固定构建](evidence/k80-gpu-v522-manual-ordinary-owner-offline-2026-11-22.json)

v522 实机手动呈现运行满 96 秒，完成 2,346 次传输，零拒绝。叠层移除后继续确认 827 次完成，持续约 35.97 秒，然后恢复原有显示路径。移除前十个完整秒每秒完成 31.0 次 DSI 传输，移除后十个完整秒为 21.8 次。对应 RGB 网格变化为每秒 20.5 和 13.1 次，场景动作未配对，尚无整屏实际 FPS。恢复原配置后一秒完成 32 次普通帧缓冲拷贝，显示接口和 MDP 计数分别推进 1／2。机主确认叠层消失后时钟仍为白色，帧率体感仍极低。已知 GPU 任务与 fence 通过，333.93 秒后自动回到 TWRP，七组保护窗口一致。 [v522 实机记录](evidence/k80-gpu-v522-manual-ordinary-owner-device-2026-11-22.json)

v523 在 96 秒诊断窗口之后继续手动翻页 7.98 秒，完成 240 次，采样像素变化 145 次。随后恢复继承配置，普通呈现一秒复制 40 次，显示接口只推进 2 次。机主报告中后段尝试过操作，具体时间未知。录像与串口对齐后，一次接近 3 秒的空队列等待落在锁屏提示文字已消失、底部指示条仍亮的时段。[v523 实机记录](evidence/k80-gpu-v523-ordinary-owner-tail-device-2026-11-22.json)

v524 为原生前缓冲呈现开放两个一秒采样窗口，模式切换和排空仍持写锁。本轮在生产者准入截止前未进入手动呈现。v525 允许剩余时间足够覆盖 65 秒呈现和 9 秒收尾的晚就绪生产者进入，并把实际截止点限制在显示资源所有者的期限内。[v524 实机记录](evidence/k80-gpu-v524-ordinary-front-cadence-device-2026-11-22.json) · [v525 构建](evidence/k80-gpu-v525-ordinary-producer-budget-offline-2026-11-22.json)

v525 的三个连续原生前缓冲窗口均约一秒。继承配置下复制 30 次、接口扫描 2 次，双 TE 下复制 31 次、扫描 59 次，恢复继承配置后复制 30 次、扫描 2 次。确认了交接后的自刷新配置会限制扫描节奏。该轮双 TE 生效一秒，持续运行、撕裂和同场景整屏动画帧率仍待验收。看门狗在 334.77 秒后回到 TWRP，七组保护窗口校验通过。[v525 实机记录](evidence/k80-gpu-v525-ordinary-producer-budget-device-2026-11-22.json)

v526 在原生前缓冲呈现期间按板级截止时间持有双 TE。继承配置的 1.006 秒内，前缓冲复制 33 次、接口扫描 2 次。双 TE 持续 38.728 秒，复制 1044 次、扫描 2332 次。退出并恢复原配置后的 1.001 秒内，复制 32 次、扫描 2 次。录像中三个条带共同确认了标记 1447，最后一个亮帧有一条解出末标记 1455；紧随其后的一帧同时拍到亮、暗条带，再下一帧三个条带全暗。由此将消失时刻限定在录像的 64.358 至 64.425 秒。两个各 38.36 秒的窗口内，锁屏文字均有 8 次完整渐亮。双 TE 下每次可分辨 1 至 3 档连续两帧保持的中间亮度，恢复原配置后 8 次均为 0 档。这是局部动画的光学对照，整屏实际帧率仍待测。已知图像和 fence 通过，CPU、GPU 采样峰值分别为 69.9 °C、60.2 °C，设备在 334.03 秒后自动回到 TWRP，七组保护窗口通过校验。[v526 实机记录](evidence/k80-gpu-v526-ordinary-cadence-owner-device-2026-11-22.json)

v527 从普通前缓冲直接接管刷新周期，跳过手动翻页、第二缓冲映射和诊断叠层。两路 VIG 的原生几何在写锁内核对，持有期间每次重新取得写锁都复核。双 TE 生效前的一秒，接口扫描 2 次，复制 19 次。随后 117.202 秒内扫描 7061 次、复制 3159 次；退出并读回原配置后的一秒，扫描 2 次、复制 0 次。该窗口没有测得整屏不同画面的 FPS。已知任务、fence 及 CPU 可见结果与 v526 已核验记录逐字一致。CPU 和 GPU 采样峰值为 70.7 °C、59.4 °C。333.91 秒后自动回到 TWRP，七组保护窗口校验通过。[v527 实机记录](evidence/k80-gpu-v527-native-front-first-device-2026-11-22.json)

v528 离线候选将既有 ScreenProbe 启动计划接入普通呈现，在双 TE 写入并读回之后发布带本次启动标识的计划。10 秒启动提前量与 14 秒完整测量流程均须落在本次显示资源期限之内。宿主回归、arm64e 完整链接与启动包回读通过，本次计划的实机执行情况见下段。[v528 构建记录](evidence/k80-gpu-v528-native-probe-window-offline-2026-11-22.json)

v528 的启动器在实机读到了同次启动的计划，随后 FrontBoard 拒绝前台启动。两个错误域均返回 4，九份串口记录一致，应用未执行。该轮双 TE 的 113.971 秒内共扫描 6866 次、复制 3086 次；读回继承配置后的 1.001 秒内扫描 2 次、复制 34 次。已知任务与 fence 通过，CPU、GPU 采样峰值分别为 71.9 °C 和 60.2 °C，335.38 秒后自动回到 TWRP，七组保护窗口一致。[v528 实机记录](evidence/k80-gpu-v528-native-probe-window-device-2026-11-22.json)

v529 将普通原生缩放器中两条源行各自颜色均匀的前缀合并计算。它按原有权重混合两种颜色，使用已核验的对齐写入，再按原路径处理有纹理的剩余像素。六个完整画面的主机对照、裁剪与逐像素测试、ASan 和 UBSan 通过。右侧边缘变化用例的主机中位数由 1.635 降至 1.423 ms；同源对照也可出现计时波动，尚无对应的 K80 时间收益或整屏 FPS 实测。[v529 构建与主机测试](evidence/k80-gpu-v529-native-flat-row-pairs-offline-2026-11-22.json)

v530 在 K80 的原生双 TE 窗口内交替运行 v528、v529 缩放算法。计入 1024 个完整的 1125×2436 至 1440×3200 滤波图层，采用 ABBA 顺序，仅在所有行线程完成后计时。每种算法各 512 层，平均耗时分别为 6.567 和 6.587 ms；四组对照各有两组更快。该锁屏负载下未见可重复的缩放收益。双 TE 的 108.54 秒内接口扫描 6539 次、前缓冲复制 2924 次。已知图像、真实 fence 和七组保护窗口校验通过。CPU、GPU 采样峰值分别为 69.9 °C 和 60.2 °C，333.42 秒后自动回到 TWRP。ScreenProbe 再次未能进入前台，整屏 FPS 与 Sheng 同场景对照仍待验证。[v530 实机记录](evidence/k80-gpu-v530-native-filter-comparison-device-2026-11-22.json)

v531 延续 v528 的普通渲染路径。v528 的 backboardd 日志发布了 9004 字节，现有串口包收回 8715 字节，第二份性能表尾部缺失。v531 在 GPU 初始化与回调完成后对第 17 个空闲串口包最多等待 18 秒，给两个时点的统计留出传输空间，仍保留最后两个显示回读包。主机回归覆盖记录就绪、已退出、丢失、截图优先和超时，完整链接和启动包回读已通过。是否能收齐两份同进程统计仍待实机验证。[v531 离线记录](evidence/k80-gpu-v531-native-render-timing-offline-2026-11-22.json)

v531 单次启动收齐 backboardd 发布的 8949 字节。开机后 112.176 至 152.184 秒内，342 次命令缓冲完成，提交至完成平均 25.45 毫秒。BoMap 的 468 次调用平均 9.91 毫秒；WaitFence 的 1218 次调用平均 4.71 毫秒，其中 414 次返回超时。用户报告中后段尝试操作，准确时刻未知。140.875 至 220.883 秒的九次 FT3683 采样均累计按下 7 次、移动 1 次、抬起 7 次。双 TE 的另一段 99.458 秒窗口内有 5990 次接口扫描与 2469 次前缓冲复制，实际手势动画帧率仍待测量。设备在 334.013 秒后自动回到 TWRP，七组保护区抽查通过。[v531 真机记录](evidence/k80-gpu-v531-native-render-timing-device-2026-11-22.json)

v532 保留 v531 的显示配置与看门狗，在导入 GPU 缓冲区并匹配 IOSurface 时缓存当前物理段的位置。每个候选仍重新从逻辑偏移零开始，逐段核对地址与长度；同尺寸、多别名和查找预算仍由原匹配器处理。主机回归覆盖 1024 个碎片段、偏移回退及间隙，既有 IOSurface 匹配测试在 4 KiB 与 16 KiB 两种夹具下通过 ASan/UBSan。K80 的 16 KiB arm64e 候选完成链接和启动包成员回读。[v532 构建记录](evidence/k80-gpu-v532-surface-span-cursor-offline-2026-11-22.json)

v532 真机上，双 TE 期间 109.081 秒内接口扫描 6571 次、普通前缓冲复制 2974 次；恢复原配置后的 1.001 秒内仍复制 34 次，接口只扫描 2 次。显示板级工作线程在所有权窗口末尾显式写回原周期，再释放显示寄存器资源。两份 backboardd 计数表收齐；40 秒内 BoMap 调用 749 次，平均 10.15 毫秒，v531 为 468 次、9.91 毫秒。工作量不同，本轮未证实映射或屏幕 FPS 改善。已知 GPU 任务通过，333.38 秒后自动回到 TWRP，七组保护区抽查一致。[v532 真机记录](evidence/k80-gpu-v532-surface-span-cursor-device-2026-11-22.json)

v533 按 backboardd 帧缓冲客户端的实际生命周期持有双 TE。启动成功时计数，关闭或最终释放时撤销，每个客户端只撤销一次。板级时钟与路由失去确认时沿用原有保留路径。旧验证采样结束不再触发周期恢复；板级资源期限与看门狗仍限定本轮持有时间。主机回归覆盖多客户端、最后一个关闭、失去前缓冲和恢复失败。实机在开机 248.372 至 249.374 秒仍有 60 次接口扫描，该秒前缓冲复制为零。随后恢复原配置的一秒内复制 5 次，接口扫描 1 次；显示资源释放回执完整。已知 GPU 任务通过，334.04 秒后自动回到 TWRP。日常长期持有、资源释放后的重新申请、实际屏幕 FPS 与 Sheng 对照仍待验证。[v533 真机记录](evidence/k80-gpu-v533-active-display-owner-device-2026-11-22.json)

v534 将板级启动等待期限与普通呈现的资源持有期限分开。板级线程持有电源与 SDE 带宽、预置 Recovery 与看门狗均已启用时，经过校验的原生写入路径才可在启动等待期结束后继续使用同一组资源。实机最后一个快刷样本在开机 279.776 至 280.776 秒，普通前缓冲复制 33 次，接口扫描 60 次。为回收而恢复原配置后的一秒内复制 34 次、接口扫描 1 次；板级资源成功交还，333.87 秒自动回到 TWRP，七组保护窗口一致。CPU/GPU 温度采样峰值分别为 73.4°C 和 60.2°C。该轮验证了同一次资源持有跨过启动期限；交还后的重新取得、日常息屏唤醒及与 Sheng 同负载的实际屏幕帧率仍待验证。[v534 真机记录](evidence/k80-gpu-v534-board-display-owner-device-2026-11-22.json)

v534 相机以相同区域对齐锁屏提示文字和白色主屏幕指示条。按至少 16 级灰度差计数，串口恢复回执前的 20 秒观察窗内，四次完整渐亮的中间亮度级数中位数为 6，四次渐暗为 4.5；回执后 20 秒内分别为 1.5 和 1。将阈值改为 8 或 32，两个窗口仍呈相同方向。指示条在相应窗口分别保持 253–255 和 252–255。录像与内核间仅有宿主接收时间的近似对应，曝光取样不能换算为实际显示 FPS。[v534 锁屏渐变录像对照](evidence/k80-gpu-v534-board-display-owner-camera-fades-2026-11-22.json)

v535 在普通 GOP 前缓冲复制后及下次绘制前，核对 64 个可见 RGB 采样点与双 TE 接口扫描计数。开机 145.904 至 150.904 秒内完成 161 次复制，其中 93 次与前次复制的网格签名不同。74 个写入间隔内，两端签名一致且接口至少跨越两个扫描边界；这些间隔之间有 42 次签名变化。端点不一致与读数失败均为零，采样累计耗时 12.365 毫秒。该数值描述采样网格和控制器时序，无法计入网格以外的变化或给出整屏实际 FPS。280.261 至 281.262 秒普通呈现仍有 60 次扫描，随后资源交还；335.50 秒回到 TWRP，七组保护区域一致。[v535 真机记录](evidence/k80-gpu-v535-native-rgb-scan-device-2026-11-22.json)

v536 将应用缓冲区映射和释放前的最新 fence 选择与完成地址读取合并到一次提交锁临界区。主机回归覆盖在途、已完成、无效目标、等待超时和拒绝路径。实际重编 9 个 arm64e 对象并完整链接 1400 项。真机普通呈现约一秒内记录到 60 次接口扫描，主动恢复原配置后的约一秒内为 1 次。五秒采样中，153 次前缓冲复制有 92 次出现 RGB 网格变化，v535 同类窗口为 161 次复制、93 次变化。两个构建的 40 秒客户端窗口负载不同，BoMap 平均墙钟由 10.69 ms 到 11.46 ms。锁屏提示文字的四个同位置、同时长录像窗口也未显示一致改善。暂以 v535 作性能对照；设备 334.11 秒后自动返回 TWRP，七组保护窗口一致。 [完整构建](evidence/k80-gpu-v536-single-fence-preflight-offline-2026-11-22.json) · [真机与温度](evidence/k80-gpu-v536-single-fence-preflight-device-2026-11-22.json) · [锁屏录像对照](evidence/k80-gpu-v536-lock-hint-comparison-2026-11-22.json)

v537 从 v535 构建，为 SMMU 页表所有者的物理地址和内核映射地址加索引。小范围重叠查询检查命中的桶并按完整后备页验证，较大范围沿用完整链表。每个所有者增加 2 KiB 桶指针，每张表页增加两个链指针。主机 ASan／UBSan 回归核对地址碰撞、4／16 KiB 边界、超长区间、失败与隔离。单次实机的 40 秒窗口中，545 次 BoMap 平均 8.43 ms，v535 为 922 次、10.69 ms。在各自末段具有相同计数的 19 个 Metal 命令缓冲（25 个渲染通道、59 次绘制）中，提交至完成回调的中位数由 25.89 ms 降至 22.64 ms。两次负载仍有差异。普通呈现的末段一秒内接口扫描 60 次，主动恢复后为 2 次；五秒 RGB 网格变化与 v535 同为 93 次。录像中手机位置有偏移，逐帧跟踪主屏指示条后，两版均通过四个 20 秒窗口的对照检查，提示文字渐变未见一致改善。设备 333.57 秒自动返回 TWRP，七组保护窗口一致。 [构建记录](evidence/k80-gpu-v537-native-table-index-offline-2026-11-22.json) · [真机记录](evidence/k80-gpu-v537-native-table-index-device-2026-11-22.json) · [提交与回调](evidence/k80-gpu-v537-metal-commit-windows-2026-11-22.json) · [录像对照](evidence/k80-gpu-v537-lock-hint-comparison-2026-11-22.json)

v566 与 v567 通过同一普通呈现路径做了两次无人值守锁屏试验。v566 对齐并保留逐像素写入，越过 v564 的未对齐写入异常。v567 使用 XNU 的 `phystokv_range` 合并连续物理地址的转换查询，保留缓存行操作和同步边界。v567 的主机回归、16 KiB arm64e 完整链接和启动包回读通过。真机选中的慢帧在 v566／v567 分别花 5.867／5.942 ms 取得导入缓冲区的 CPU 可见性，复制分别花 5.870／5.516 ms。各自普通呈现窗口为 24.51／30.53 次复制每秒，窗口和负载未逐帧配对，暂以 v566 作为性能比较基线。v567 的 ScreenProbe 已收到计划，前台服务返回代码 4，应用没有执行。补录采样约 12.48 帧/秒，实体屏幕整屏交互帧率仍待量测。v567 的 GPU 已知图像和 fence 通过，CPU／GPU 温度采样峰值 71.9°C／59.8°C，334.395 秒自动回到 TWRP，七组保护窗口读回一致。 [v566 实机证据](evidence/k80-gpu-v566-guarded-device-2026-11-22.json) · [v567 启动包](evidence/k80-gpu-v567-guarded-package-2026-11-22.json) · [v567 实机证据](evidence/k80-gpu-v567-guarded-device-2026-11-22.json)

v568 以 v566 为基线，全局排空时使用同一个真实 CP 时间戳处理提交所有者内所有已完成的队列。单队列等待和未到达 fence 的工作仍走原边界。实际 Ring、Submit 和 VM 退役源码的 ASan／UBSan 对照覆盖三个已完成任务分布在两条队列、第四个任务尚未完成的情况。缓存同步由两次减为一次，后续任务和引用保留。重编 14 个对象，完整链接 1,400 个对象，UniXNU verify 和独立启动包回读通过。真机已知图像、fence 和 CPU 读回通过，333.913 秒自动返回 TWRP，七组保护窗口一致，CPU／GPU 温度采样峰值 71.9°C／59.8°C。 [v568 启动包](evidence/k80-gpu-v568-guarded-package-2026-11-22.json) · [v568 实机证据](evidence/k80-gpu-v568-guarded-device-2026-11-22.json)

v568 在 9.001 秒普通呈现窗口内完成 306 次复制，约 34.00 次/秒。固定五秒网格窗口内有 97 次采样变化，v566 为 98 次。对设备相同根卷与 RAM overlay 的本机副本分别提取 Turnip，二进制逐字节相同，并与锁定的 v290 构建回执及源码哈希吻合。该 Turnip 的 Darwin 提交固定使用内核队列 0，因此无法把锁屏复制计数差异归因于跨队列优化。相机实际采样约 12.48 帧/秒，整屏交互 FPS 仍待验证。已核对 houji 的双向 16 KiB 缓存一致性实验及 K80 厂商 GPU SMMU 的 `dma-coherent` 属性，K80 的当前 IOSurface 映射仍需对应硬件验证。 [精确源码与对照数据](evidence/k80-gpu-v568-guarded-device-2026-11-22.json)

同类移植里，Xiaomi 13 Fuxi 的脚本负载曾测得 Core Animation 每秒约 34 次交换、面板约 24 次新帧，作者将固定排空等待和 GPU 队列等待列为候选瓶颈。Sheng 官方路径把显示到达、真实 GPU fence 和扫描锁存分段记录，直扫采用本机板级条件。Pipa 的重复观测表明，首页是否含小组件及文件夹就能改变测量值，不能用不同页面比较优化前后。K80 的下一项同负载对照应保持扫描布局、缓冲所有权和手势一致，再隔离呈现节拍变化。 [Fuxi 扫描实测](https://github.com/bangprovn/ios-fuxi/blob/main/docs-lanes/gpu-scanout.md#drain-floor-and-wait-counters-fuxiscandrainus) · [UniXNU 显示移植](https://unixnu.com/porting/display) · [Pipa 呈现记录](https://github.com/xVanTuring/UniXNU-pipa/blob/main/README.md)

同为 SM8650 的 Xiaomi 14 houji 在 `98bc0960f96076de8e8d16efcfb0c0603b166b85` 的 r278 记录中保留固件自刷新，MDP 在 4.003 秒内推进 483 次。该轮仍有原位复制、撕裂和开关应用动画卡顿。Sheng 的官方板级测试中，面板自行刷新，两路管线的地址变更可由 CTL flush 锁存。Fuxi 的手动路径则由显示驱动接管，关闭继承自刷新并逐帧发出 CTL START。这些记录没有复现 K80 定时测试结束、恢复 `0x8000003c` 后显示接口每秒只推进约两次的过程。K80 的固件交接节拍和结束时的恢复路径都需要纳入常规呈现设计。 [houji r278 记录](https://github.com/lonzzi/UniXNU-houji/blob/98bc0960f96076de8e8d16efcfb0c0603b166b85/docs/device-tests.md#r278--关闭早期工作区后恢复桌面取得硬件时序) · [Sheng 板级路径](https://unixnu.com/zh/porting/display#读取显示管线) · [Fuxi 显示接管](https://github.com/bangprovn/ios-fuxi/blob/main/docs-lanes/gpu-scanout.md)

光学对照工具接受每台设备独立指定的顺时针旋转角，裁剪坐标仍基于录像原始画面。旋转后继续使用原始录像摘要与 PTS。合成横置录像与原画面的计数和比较结论一致，独立采集时钟回归通过。本机相机采样率仍限制可直接确认的帧数。 [光学对照命令](../scripts/compare-ios26-screen-fps.py)

v389／v390 的双缓冲 DSI 观测上限为 500 ms 和 32 次尝试。离线回放可将覆盖完整的 250 ms 比较窗与 ScreenProbe v3 的 10 秒测量期按 uptime 对齐。主机测试覆盖部分重叠、错开、应用提前停止及达到尝试上限。两者重叠仍需对应同次启动和场景。 [v389／v390 时间窗对照](evidence/k80-render-v389-v390-comparison-2026-11-20.json)

v391／v392 的配对回放分别报告提交与生产者等待、源面缓存同步、CPU 拷贝和 DSI 编程至完成的分位数。两份长包都覆盖固定窗口时才计算分位数差值。v366 历史锁屏样本在同样的前 250 ms 内有 7 次 GPU 路径完成，四项中位数分别为 11.84、0.32、9.73 和 12.58 ms。该样本使用 2-TE，当前对照使用 1-TE。 [固定输入与历史基准](evidence/k80-render-v391-v392-comparison-2026-11-20.json)

在 v366 历史 500 ms 窗口内，DSI 编程至确认完成的时间区间合计重叠 205.688 ms。15 个相邻帧对中，有 14 个后续请求早于前一帧的编程时间。该记录只提供请求时间，v396 的实际入队延迟和 DSI 观察间隔需用同场景实录测量。 [占用时间复核](evidence/k80-gpu-v396-dsi-queued-successor-offline-2026-11-20.json)

v335 的 120 ms 归档窗口内，TE 计数增加 14，INTF 和 MDP 帧计数未增加。v385／v386 对照沿用同一固件、面板交接和 1-TE 配置，只改变软件刷新默认值及启动身份。持续同场景的完整可见帧率仍待测。 [60／120 Hz 对照清单](evidence/k80-render-v385-v386-comparison-2026-11-20.json)

v386 和 v387 使用相同的 120 Hz 软件刷新及 1-TE 配置，根镜像、固件和菜单也逐项核对一致。两版串口短包和长包已通过主机回放。v387 的成功路径在持有显示写锁期间同步缓存，设备上的锁持有时间、竞争频率和对可见帧率的影响仍待实测。 [v386／v387 对照](evidence/k80-render-v386-v387-comparison-2026-11-20.json)
