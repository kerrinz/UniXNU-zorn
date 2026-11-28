# K80 独立 unixnu64 存储

## iOS 26.6.2 Data

启用 `zorn26_data_write=1` 的 iOS 26 启动包使用独立的 4 GiB 日志式 HFSX Data 卷。UniXNU RamBlock 将原始种子保留在内核内，把变更页写入专用 `unixnu` 分区。K80 UFS 后端在接入前核对两份 GPT、固定窗口和种子摘要。PID 1 挂载成功后才初始化 `/private/var` 并启动系统服务。

该卷从 `unixnu` 相对块 15,466,496 开始，占 1,048,609 个 4 KiB 块，绝对 LBA 范围为 62,738,176 至 63,786,784。首块是固定种子的 SHNGDATA 头，接下来是 32 个位图块，其余块用于变更页。启动内核通过只读根镜像叠加层带入新的 PID 1。首次启动与恢复启动使用不同启动标识。两轮临时启动分别在 334.36 和 334.25 秒后自动返回 TWRP。两份 Recovery 快照中的初始化标记及 23 个系统容器标识一致。[实机与构建记录](evidence/k80-ios26-persistent-data-preflight.json)

连续验收可使用 `capture-data-overlay.py --clone-continuity-snapshot`。采集工具校验本轮清单固定的上一份原始快照，在同一文件系统生成写时复制镜像，再完整读取设备位图和当前有效页。位图空缺由固定种子补齐，本机仅写入内容变化的页，整份镜像继续计算 SHA-256。克隆模式适用于支持 APFS 文件克隆的本机目录。

2026-11-26 按机主明确授权执行一次 iOS26 Data 逻辑重置：核对旧完整快照后，仅写相对块 15,466,496 起的 33 个元数据块，使用独立 reset claim 和新种子。旧有效页因此不再可见，未做安全擦除，也未改布局、Android 或历史 iPadOS17 Data。`5356d567` 单次启动后自动返回 TWRP，新的完整快照另行归档。后续应使用本轮新种子／头部和快照，不将旧 Data 的克隆连续性当作新 Data 验证。[精确输入与结果](evidence/k80-ios26-fresh-data-reset-2026-11-26.json) · [工具说明](../patches/storage/ios26-unixnu-ramblock/README-fresh-data.md)

## 2026-11-01 存储迁移记录

机主完整线刷 Android 后，要求为 iOS 预留 64 GiB 并保留 Android 系统。在线缩容成功，保留了 Android 数据。下文记录当时验证的 iPadOS 17.7.11 / Darwin 23 布局及其 Data 卷。

## 当前布局

- 目标：92988a43 / zorn / slot A，OrangeFox R12.0。保持槽位A，不操作CC9 f85d4270。
- Android userdata：sda34，4096字节LBA3112704..47271679，168.453125GiB。原起点、类型和uniqueGUID保留。
- iOS unixnu：sda35，LBA47271680..64048895，64GiB；uniqueGUID b279731f-ccad-4ef5-a8b7-e7440cd08de3。
- OS/SystemOS：原SHNGROOT镜像9382658048字节，完整读回SHA fd43ee7035ce185ce4215ac93fdc006fd784a54b3b7442e21457c226cbe03093；运行时只读。
- Data：unixnu相对16GiB（4194304块），初始8GiB逻辑APFS/COW，2097217块窗口、65块头/bitmap。UUID C7D77FF3-6437-4C4A-8E05-E8E239AC1641。
- 日志：unixnu相对2291712的单4KiB块；misc recovery BCB仍仅变更前864字节，尾部保留、整页读回。

64GiB是专用分区大小，当前Data实际容量仍8GiB，其余空间保留。历史userdata相对192GiB/cookie2dde8229以及slotB的启动资格均已失效，不可拿旧镜像在此布局启动。默认42、桌面3a及历史manifest/归档不覆盖。

## 根目录源码与打包

`UniXNU-zorn/storage/unixnu64.json`与`uefi-zorn/payload/storage/unixnu64.json`保存相同分区描述。UFS构建必须同时显式选择：

```sh
UNIXNU_ZORN_STORAGE_PROFILE=unixnu64
UNIXNU_ZORN_DATA_PROFILE=8g
```

实际编译加入`ZORN_UNIXNU64=1`，严格选择唯一unixnu名称/实际typeGUID/uniqueGUID/边界，拒绝回退Android userdata。原传输锁、GPT CRC、Data/CDB边界和单日志块限制保持。

低层负载打包新增成对参数（仍需完整既有参数，不单独构成可启动命令）：

```sh
--storage-profile uefi-zorn/payload/storage/unixnu64.json
--storage-build-proof out/zorn/dual-system-reinstall-20261101/storage-kernel-proof.json
```

打包器核对描述、8GiB Data配置和实际kernel SHA，并生成`.storage.json`旁证；它不把旧内核改成新分区，也不授予启动/设备I/O权限。实际新内核e32880346be9156d0c35f2b1f49ca0bf831fa12e1d4e18d43b795e0df1896acb已完成独立start.s/最终存储调用及iOS17原始ABI核对。构建原始系统镜像时，格式2根board的容量已改为64GiB；固定历史compat/legacy/board.toml的SHA保持不动。

**上游`unixnu build userdata`仍会打印`fastboot flash userdata`。那只是旧命令模板，此布局禁止执行。原始iOS镜像的目标只可能是已核验的unixnu。** 当前已经安装完成，正常调试不需要重刷系统、重建GPT或重新初始化Data。

## 已完成的新设备验证

首次初始化和保留Data/原触控两轮均从Recovery起步、freshBCB整页读回、临时fastboot boot，使用原独立watchdog和600秒回收上限。第二轮396.65秒自动回OrangeFox，新日志89c60012…；DKEEP从state1转state2且cookie2d931234相同，Data错误0、原八核门槛通过、亮度读回64。触控2243读取/0坏帧、2242解码、235个HID报告/最后返回0，机主确认解锁和点按正常。边缘观察器未安装（install_error3），没有把它记成触控优化成功。

第一轮没有完整覆盖300秒GUI窗口；第二轮快照319420ms，仍不构成长时间稳定性、性能或系统多指验收。Android系统和槽位A保留，但本次未实际启动Android验收双向切换。当前手机已回OrangeFox。

`read-zorn-log.py --storage-profile unixnu64`只读新分区日志；固定runner的显式`--unixnu64-install-trial`只接受新存储准入文件，不能把已经consumed的两份ready再次启动。此次安装/保留结果见[完整证据](evidence/dual-system-reinstall-2026-11-01.json)。本机完整原始材料在`out/zorn/dual-system-reinstall-20261101/`。
