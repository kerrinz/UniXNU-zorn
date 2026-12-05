# K80 iOS26 v234：固定异常来源事件

目标active，严格禁止逆向、反汇编、符号化、寄存器/回溯分析。先读[v233实测](handoff-2026-11-15-k80-ios26-gpu-v233-active.md)、AGENTS。

v234独立kernel-only固定来源事件候选，沿用229根193e5f01/probe229/frontend226/Rust214和全部真实GPU输入。新增源事件日志仅用编译期常量，不读取msg、异常参数、PC、寄存器、地址或回溯，不新增或调用任何指令读取/解码函数。公开sleh.c的23个静态fatal调用通过同一语句内逗号宏先记录来源再调用原真实handler，原条件及参数求值保留；6个现有specific fatal分支和通用入口各增加固定枚举调用。原handler及全部控制流/参数恢复逐字节通过；原所选sleh.o按原recipe重编字节一致，实际新增对象由同一编译输入集生成。first-successful-global-source-event只做一次原子CAS，不分配、sleep、重试、reset或硬件写；并发时不等于最终formatter赢家，不当作根因或PC映射。仅在原格式模板unmatched时以保留区8000+class上报，同一个63B包、原39帧/119808B及USB资源保留策略不变。25个实际预处理可达class与源表SHA固定到内核/decoder，未编入类别拒绝。源码常量logger/语句条件与一次参数求值、全部源枚举到真实sender、784进度上下文ASanUBSan通过；100组源记录并发及USB所有者竞争TSan通过；实际producer、52普通parser/83terminal/41新源事件含capture边界通过。canonical模板/格式捕获、cache/getter/原macro实现逐字节不变，明确复用233相同实现的测试而非冒充234新执行。最初消息字符串比对方案已在离线淘汰并完整归档，最终为纯源码常量并重新编译/链接；早期producer fixture缺失和未按编译条件过滤的测试/数据亦保存。完整kernel2c278376/bootca8b2d0e，1398输入24重编51头0undefined，FAT仅kernel变化；FD/ADT/菜单/根不变。20拒绝与check-only通过，新scope绑定源事件选择及相同编译class表SHA；无新root安装或布局写，未启动234。

B234：`out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/k80-gpu-v234-source-fault-event-0008a13dd390479ebdb62c1d1b943531`。源码：`out/zorn/ios26-feasibility-20261107/source/os/ios26/gpu-v234-source-fault-event-0008a13dd390479ebdb62c1d1b943531`。kernel/USB/record为2340008a13dd390479ebdb62c1d1b943531；普通probe仍22965f3efb4a587473a9caebe54d7a99aea。启动仅launch-command.json中的receiver入口，不单独执行inner、复用claim或重试。源模板ID是我们新增日志协议中的静态字面量分类，不能当作PC或调用点映射。

[准备证据](evidence/k80-gpu-v234-source-fault-event-ready-2026-11-15.json)。[源码补丁](out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/k80-gpu-v234-source-fault-event-0008a13dd390479ebdb62c1d1b943531/source-fault234-final.patch)。


v234单次结束并自动回收，本段替代未启动状态：v234仅单次receiver-first试验，89.983秒自动回TWRP，session88540 receiverexit1/inner0，fastboot传输成功不等于XNU启动。未发现本轮CDC端口、0B/0帧，原log块未变化且仅旧artifact记录；根挂载、PID1、panic分支、新来源事件与GPU均无法验证。不能按约90s时序推断具体panic原因、SLEH改动或0008前缀nonce是根因。七组保护及完整BCB通过，229根193e5f01未写，已消耗claim不重试。离线进一步证明SLEH原/新依赖除新源和诊断头外相同，未发现header路径shadow；实际所选IOMemoryDescriptor185与NativeAdrenoMemory源码按原recipe重编字节相同。OSPtr私有opt-in造成_mappings的预期别名差异，强制求值后各TU析构均noexcept，size96/align8/_mappings offset24及方法声明一致，尚未证实ABI缺陷，未盲改PAC/接口。 [证据](evidence/k80-gpu-v234-source-fault-event-observed-2026-11-15.json)。
目标active。保留234完整未观测来源及两版离线构建，不重试同候选。继续最小化早期异常单元改动，下一候选恢复已核验原SLEH对象，在已有结构化错误reason路径作有界固定文字类别识别，仅上报枚举，不读取或输出PC/地址/寄存器/回溯，不作指令读取/解码。根因仍未知；source-only检查不能冒充硬件验证。


v236后续离线进展：用户要求取得真实panic全文，已停止将枚举分类作为解决方案；235保持未部署。官方/GitHub精确来源与哈希记录于 `out/zorn/panic-log-source-research-20261115/sources.json`。新236基于233且保留原SLEH对象，在公开源formatter处用va_copy保存最多4095B原因正文，并通过已有K80 CDC单次DMA导出原因、paniclog及msgbuf，标明长度/CRC/尾标记/截断，不解释原始地址或寄存器/回溯。独立528KiB预分配，最多400KiB包，总529408B，原控制/正常发送/清理及Recovery主体源码不变。完整kernel df362bba/boot8d8f27c9；候选与精确包位于 `out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/k80-gpu-v236-raw-panic-cdc-d4cbf359f38e462ca61f526d01b34edc`。相关ASanUBSan、TSan、实际正常producer/parser/capture及大包PTY通过，完整构建与21拒绝/check-only通过。本段时点未启动236，真实日志及GPU根因仍未验证。见[准备证据](evidence/k80-gpu-v236-raw-panic-cdc-ready-2026-11-15.json)。目标active，保持自动Recovery及现有保护边界。


v236已单次观测，本段替代236未启动状态：v236单次receiver-first启动，200.410秒自动回TWRP。收到139061B，其中14个当前身份普通帧6794B，及132267B原始panic包。包自身长度/CRC/尾标记通过，但头部tag为旧平台180df534而非d4cbf359；主解析器正确拒绝，未通过日志验收。源码证明新USB include解析到未覆盖的旧platform/ZornPlatformTrialIdentity26.h；原53头检查未覆盖该新增身份依赖，属于本轮日志集成错误，不是GPU根因。原始诊断另行标记unqualified，1050B原因未被新增捕获截断，首句报告kernel PAC认证失败，未解释地址、寄存器或回溯；msgbuf快照131072B，paniclog缓冲不可用明确标记。七组保护及完整BCB通过，229根未写。保持单次不重试；下一候选修正身份传递并校验实际依赖。 [证据](evidence/k80-gpu-v236-raw-panic-cdc-observed-2026-11-15.json)。目标active，不复用236 claim。


v237后续候选：v237修正236原始panic包旧身份：USB不再自行include身份头，改由Recovery实际所选身份经同类型C接口传入。检查全部新编译单元的实际身份依赖必须被VFS覆盖且内容等于本轮tag；无依赖文件的IOUserClient/debug另以原实际参数生成依赖，未改对象。host sender直接include实际Recovery目标头，并用本轮tag严格解码输出，覆盖236遗漏。236二进制协议、4096B原因/256KiBpaniclog/128KiBmsgbuf、528KiB预分配、单次400KiB包、39帧529408B上限、控制/清理/Recovery均不变；GPU和已安装229根未改。完整kernel ef34a9d8/boot02d91edf，23重编/1398输入/0undefined；相关ASanUBSan/TSan、实际producer/parser/capture/大包PTY、23拒绝及check-only通过。未启动237；PAC错误属于待复核症状，尚无GPU根因。 [准备证据](evidence/k80-gpu-v237-panic-identity-ready-2026-11-15.json)。构建路径 `out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/k80-gpu-v237-panic-identity-fe0210f9e7fc49a0a6df60de689992dd`。目标active，单次receiver-first入口见候选launch-command.json。


v237已单次观测，本段替代237未启动状态：v237仅单次receiver-first启动，199.836秒自动回TWRP，session6164 exit0/inner0。收到139061B：14个当前fe0210f9普通帧6794B与132267B完整原始panic包；精确身份、长度、CRC36b99be0及尾标记通过，无截断或解析错误。首次按当前精确构建校验并保存1050B格式化panic原因全文，首句报告内核PAC认证失败；原始地址、寄存器与回溯仅留作原始日志，不解释、不符号化或逆向。128KiB msgbuf快照完整送达但为有限并发环快照，不等于全部启动历史；paniclog缓冲仍不可用(flags256)，没有冒充完整kernel paniclog。终止源census request6/ack5/state2，registerService已返回；最后普通point5/ack5，普通Metal probe phase1，渲染/正常退出未验收。七组保护及完整BCB通过，229根未写。236身份头缺陷修复实测有效，GPU PAC根因仍未知；下一步先补齐实际XNU paniclog缓冲条件并继续公开源码接口/生命周期调试。 [证据](evidence/k80-gpu-v237-panic-identity-observed-2026-11-16.json)。目标active，不复用237 claim。
