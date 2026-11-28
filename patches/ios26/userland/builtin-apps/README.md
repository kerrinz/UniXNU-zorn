# 历史系统 App 诊断试验

此目录不是 UniXNU 要求的目录，也不是已验收的系统 App 适配组件。它保留早期诊断和对照构建的源码，供核对历史镜像输入；目录存在本身不表示这些程序被当前构建选用。

- `InspectBuiltinApps.mm`、`StageStockApps.c` 和相关 `.inc` 是历史用户态查询、暂存和注册试验，未解决天气、计算器的实际注册。不要将它们作为默认启动依赖。
- `compose-*.py`、`prepare-*.py` 是主机侧镜像组成工具；`check-*.py` 是主机侧结果检查器。它们与手机上运行的补丁有不同作用，不能用文件数代表运行时修改范围。
- 当前内核 union 候选未新增或选用 `zorn-stage-stock-apps`、`zorn-app-check`，仍保留既有 houji 注册基线。该基线也不代表系统 App 恢复已经通过。

后续按原版 App 清单、UniXNU 已有启动和目录机制修复必要接口。`skipsetup` 与用户 Data 保留；未经必要性和实机结果验证，不把用户态试验并入通用 release。

[UniXNU PR #41](https://github.com/UniXNU/UniXNU/pull/41) 的内核复制方案解决 Data 挂载遮住暂存应用目录的问题，随后仍由原生迁移服务安装。它不要求创建本目录。K80 当前已观察到原生服务枚举目录并打开实际 App 文件，尚需查明后续识别和注册失败的原因；增加复制或注册程序本身不是修复依据。

实际输入、失败结果及当前内核修正见 [原生 union 记录](../../../../docs/evidence/k80-ios26-native-union-offline-2026-11-25.json) 和 [系统 App 试验记录](../../../../docs/evidence/k80-ios26-built-in-apps-initial-audit.json)。
