# Redmi K80 iOS 26 GPU 与显示交接

## 从这里接续

目标处于暂停状态。最近一次 v506 临时启动已结束，运行器确认设备在 **333.65 秒**后自动回到 TWRP，单次启动凭据已消耗。恢复目标后的第一步是**离线重放 v506 归档**，对照 v505 的呈现节拍和恢复时间。v506 的显示结果、已知图像、保护区比对、温度和光学指标仍待独立解码。 [v506 运行回执](../../out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/k80-gpu-v506-manual-pace-hint-e7127fb684714afa9ec59ea98ebf58c4/observation-v506/trial/run.json) · [v506 构建](evidence/k80-gpu-v506-manual-pace-hint-offline-2026-11-21.json)

在本机原工作区执行。最后的参数 0 是已确认的运行器退出码。验证成功后才归档输出。

```sh
cd /Volumes/macData/projects/ios-zorn
build=out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/k80-gpu-v506-manual-pace-hint-e7127fb684714afa9ec59ea98ebf58c4
obs="$build/observation-v506"
record=UniXNU-zorn/docs/evidence/k80-gpu-v506-manual-pace-hint-offline-2026-11-21.json
report=$(mktemp "$build/v506-replay.XXXXXX") &&
    python3 -B "$obs/verify506.py" "$obs" "$record" 0 > "$report" &&
    mv -n "$report" "$build/evidence-verified.json"
```

- v506 启动 ID 为 `e7127fb684714afa9ec59ea98ebf58c4`，启动镜像 SHA-256 为 `ca7f18ad2878839e0516e24a910ed96686f425627b1d021247c0a1b3be2981c6`，内核 SHA-256 为 `cfc4362fcd63ea51fcebc04c6a207a4f7eff09336b2aec36f1412b76b45476db`。
- `observation-v506/` 含 `bundle.json`、`live-bundle.json`、`admission.json`、`camera.json` 和 `camera.mp4`。`trial/` 内有原始 CDC、串口接收回执、已消耗的凭据和恢复读回。若完整成功路径的验证器报错，保留错误与原始归档，按实际终态核验。 [v502 准入拒绝先例](evidence/k80-gpu-v502-extended-manual-owner-device-2026-11-21.json)
- 对照手动 DSI、传输等待、长间隔及恢复后拷贝计数，同时核验 GPU 已知任务、温度和七组保护区。v506 在 v505 上复用 v503 补丁，用原子截止时间选择软件节拍，提交与缓冲区退役继续受原写锁和 DSI 完成检查约束。单轮手势或画面不同的差异应记录为观察值。 [节拍补丁](../patches/gpu/ios26-manual-pace-hint503/candidate.patch)
- 光学重放可调用现有解码器的 `inspect(video, evidence, segments, 506)`。用 v505 的三条标记坐标作为起点，再按 v506 画面核对几何。标记推进用于确认屏幕上可见变化的下界。 [光学解码器](../patches/gpu/ios26-discard-replaced-overlay496/inspect-marker-quorum.py)

## 已验证的基线

- **v505** 约 60.36 秒内确认 1,536 次手动 DSI 传输，零拒绝。恢复原尺寸画面时复用两条插值行，主机回归逐像素一致。实机从手动窗口结束到恢复后采样开始的时间由 v504 的 **1,847.249 ms** 降至 **444.280 ms**。这个区间包含像素和扫描配置恢复、DSI 确认以及进入采样的开销。切回自刷新后约一秒，INTF 和 MDP 计数仍各增加 2、3。GPU 已知图像、fence 和七组存储保护检查通过，333.63 秒自动回到 TWRP。 [v505 实机记录](evidence/k80-gpu-v505-restore-cached-rows-device-2026-11-21.json)
- **v504** 在 72 秒候选窗口内因 1,536 次尝试上限在 60.14 秒结束。走的是提前 10 秒通知 ScreenProbe 的原路径。v504 新增的紧预算直接启动分支仅通过主机测试。 [v504 实机记录](evidence/k80-gpu-v504-ordinary-deadline-device-2026-11-21.json)
- **v500／v501 人工验证**。v501 先去除叠层，随后继续约 12 秒手动呈现，确认 126 次 DSI 传输。用户录像约 37.3 秒去掉叠层时仍按住状态栏左侧下拉，约 47 秒切至控制中心，约 53 秒回到左侧下拉。恢复 `0x8000003c` 后约一秒有 17 次缓冲拷贝，INTF／MDP 仅增 2／3，和 v500 的慢节拍一致。现有证据仍未分离扫描布局恢复和自刷新配置各自的影响。录像是播放器回放录屏，容器帧率和跨手势观感无法验证同负载实际 FPS。 [人工录像对照](evidence/k80-gpu-v501-owner-recording-2026-11-21.json)

## 下一阶段与边界

在 92988a43／zorn／slot A 的 iOS 26.6.2（23G90）16 KiB arm64e 路线上，优先解决交接后的低更新率。沿用已验证的双缓冲所有权、DSI 完成判据和退出流程。有人协助时，让同一个连续手势覆盖模式切换，并将光学新帧、DSI 完成与上游缓冲拷贝分别对齐。完整验收仍需同一精确构建的 GPU 固件认证与 GMU/HFI、已知图像与真实 fence、Metal 设备／客户端／pipeline／渲染／呈现及资源生命周期证据。最终比较为和 UniXNU-Sheng 同负载的实际屏幕帧率。当前 ScreenProbe 前台启动仍欠实机成功证据，v267 的 Metal 结果保留作历史参考。FT3683 的点按、滑动、抬起、触点身份和边缘行为等到有人值守再验收。 [iOS 26 主线](ios26-mainline.md) · [K80／Sheng 比较基线](evidence/k80-sheng-screen-probe-comparison-offline-2026-11-20.json) · [历史 Metal 实机](evidence/k80-metal-v267-shared-probe-observed-2026-11-17.json) · [触控历史接点](handoff-2026-11-19-k80-ios26-v363-v367-followup.md)

未来设备操作沿用本机 SDK 37.0.1，路径为 `/Users/kerrinz/env/android_sdk/platform-tools`，ADB 默认 5037。从核验过的 TWRP 出发，使用新 scope／ready／claim 与独立归档。继续用已审核的固定运行器、300 秒独立看门狗、600 秒宿主等待上限及零重试的单次 RAM 启动。根和 Data 保持只读，维持 Android、Recovery、iPadOS17 与 Data 的保护边界，核对 BCB 整页及尾部。无法回到 Recovery 时停止设备操作并保存证据。严格禁止反汇编和逆向。 [存储边界](storage-unixnu64.md) · [设备规则](../AGENTS.md)

接手请使用**本机原工作区**。UniXNU-zorn 的 HEAD 为 `115929041f4f3cd9a4418d15fdf41bc64f96b6e9`，uefi-zorn 的 HEAD 为 `1e43a1d334956a9882bc95d6bc78f58e747ab830`。UniXNU-zorn 有大量已暂存改动以及未暂存、未跟踪内容。只克隆 HEAD 会缺少当前补丁、证据和 Git 外的 `out/` 归档。保留现有 iPadOS17 兼容源码及历史产物。继续仅暂存，收到明确指令后才提交或推送。
