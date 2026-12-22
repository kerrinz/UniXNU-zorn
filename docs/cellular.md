# K80 蜂窝基带

在 iOS 26.6.2 上，K80 的板级 WDS 客户端已能将非漫游 IPv4 会话交给 configd，供原版 Safari 使用。实验性 MPSS 冷启动默认关闭，设备记录保持 `implemented`。本轮实机基于未提交的工作区。原生 CommCenter 管理、IPv6、长期驻网和休眠唤醒仍未验收。[设备适配记录](../porting.toml) · [UniXNU 基带与移动网络指南](https://unixnu.com/zh/porting/baseband)

## 系统数据模式

构建 23G90 时使用 `--zorn-audio`，让 `ZORN_MPSS_GLINK_SOURCE` 指向 UniXNU-houji 的 `kernel/overlay/iokit/Kernel/houji-ufs-root/battery/QcomGlink.c`。这样会同时编入 IPA 映射和 MPSS GLINK。沿用匹配的 DMA FD、独立看门狗和 Recovery 回读。打包使用 `--zorn-audio-adt --mpss-dma-fd <FD> --zorn-mpss boot --mpss-stop-seconds 180 --mpss-rmtfs-readonly --mpss-rmtfs-shadow --mpss-system-data`，同时保留 `zorn26_trial_seconds=300`。仅在本次启动的 RAM 快照内接受 RMTFS 写请求。系统数据模式不装载 Mav25 固件，也不依赖 CommCenter 实验对象。省略最后一个选项时，独立诊断包仍使用 r493 的作用域测试。

`zmsys=1` 在 IPCRTR 初始化时选择板级客户端。收到 USIM 就绪、归属网注册、PS 附着、WDS 连接和有效设置后，驱动在 en1 上提供局部 DHCP 和 ARP。configd 使用 WDS 的地址、DNS 和 MTU 配置系统网络，en0 留给 Wi-Fi。该模式不发内核 HTTP 请求。检查 `data owner=en1`、`published=1`、DHCP ACK 和 `v4=1`，再结合网页实际渲染和 IPA 双向计数判断 Safari 是否可用。不要仅凭端口流量判断具体应用的状态。

## MPSS 固件布局预检

沿用 r399 的 `--zorn-audio`，启动参数 `zorn_mpss_probe=1` 开启探测，默认关闭。音频探测到达 stage 5 后，在 ADSP 线程启动前串行读取 modemfirmware_a 的 image/modem_dtb.b00 和 image/modem.b00 及对应分段目录项。复用 QcomMdt 解析头部并按小米 pineapple.dtsi 的 q6_mpss_dtb_mem 和 mpss_mem 检查各加载段的位置。不写 MPSS 镜像区或 DSM，不调用 PAS。

小米 qcom_q6v5_pas.c 的 pineapple_mpss_resource 指定 DTB PAS 0x26、主镜像 PAS 4 和 32 位 DMA。UEFI MemoryMapLib.c 的 PIL_Reserved 从 0x8bc00000 起，长度 0x17580000，覆盖两段。预检同时持有两份物理连续的头部与哈希段，检查末地址低于 4 GiB 后释放。r405 连续分配的两份元数据为 5296 和 9264 字节，物理地址高 32 位均为 9，故两项返回 -7。配套 FD 从 DXE 堆末尾预留 [0xd39f0000, 0xd3a00000)，打包选项 --mpss-dma-fd 校验散列并开启 zm32=1。探测会分两个 32 KiB 槽写入、逐字节回读并清零。

日志 `K80 MPSS preflight dtb=0 modem=0` 表示两组分段布局和元数据准备成功。正值小于 1000 为打开文件的 errno，超过 1000 为 1000 减解析返回值。-12 表示 DMA 准备失败，-5 表示元数据读取失败，-7 表示范围或布局异常。无日志时先查音频 stage 和启动参数。

## MPSS 事件与共享内存

同一开关启用 MPSS 的 IPCC 接收中断。共享中断处理函数清除门铃并分发事件，ADSP 工作线程在首次映射、开启接收和收到事件时读取 AP→MPSS 分区（PID 0/1）。不写 SMEM，不推进 FIFO，不发送重启确认。

`K80 MPSS smem=0` 表示分区扫描成功。items 十六进制位 0 至 4 依次对应 SMP2P 入站 435、出站 428、GLINK 描述符 478、发送 479、接收 480。valid=1 时 slave 位 0、1、2、3、7 对应 fatal、ready、handover、stop-ack、shutdown-ack。rings=1 只说明两端游标在各自队列范围内且对齐。探测模式不协商 IPCRTR 通道，冷启动基带前允许缺项。

## 电源与内存交接

探测模式按小米 pineapple-regulators.dtsi 解析 xo.lvl、cx.lvl 和 mss.lvl。modem_pas 的 mx-supply 指向 VDD_MODEM_LEVEL，取 NOM_L1（320），CX 取 TURBO（384）。K80 MPSS rpmh=0 且 writes 非零表示已从本次启动的 cmd-db 生成 TCS 命令，未提交。实验分支核对 XO 地址及等级后沿用 ADSP 持有的 3 级 XO，只提交 CX、MSS。共享 CX 和 MSS 释放仍待处理。

小米 qcom_q6v5_pas.c 的 pineapple_mpss_resource 启用 ssr_hyp_assign_mem。启动前需确认 mpss_dsm_mem（0x86b00000，0x4900000）、mpss_dsm_mem_2（0x8b400000，0x800000）和 qlink_logging_mem（0x84800000，0x200000）的 HLOS 归属，再通过平台接口交给 MSS_MSA。小米 mpss_dsm_hyp_assign_control 在启动时直接声明源为 HLOS，在回收时声明源为 MSS_MSA，由 SCM 按段接受或拒绝。这一路径没有先查询 VM 的接口。三段均在 PIL_Reserved 之外，当前 UEFI 表没有单列它们。不能根据地址空洞推断所有权。后续顺序为总线带宽、AOP modem load_state、XO 和电源、DTB 认证复位、主镜像加载认证复位、等待 SMP2P ready。

ZornBootMemoryDxe 原有逻辑会扣除实时 FDT 的 reserved-memory。新增三段固定排除，避免 FDT 缺项时将其作为 GCD 空洞补入系统内存。仅影响新增内存，不改已有映射。主机提取原 Subtract 函数验证了跨区切分及重复扣除。XNU 探测前检查五段范围与 gPhysBase/gPhysSize 的交集，冲突时退出。r406 已重建 FD，尚未验证实际 VM 归属。

DSM 描述符按小米 qcom_scm_assign_mem 的 SMC64 布局生成，限于设备树三段固定范围。预检日志第三项 dsm=0 表示连续 DMA 缓冲区和三个描述符已准备成功。探测入口只调用 mpssDsm(false)，不改变归属。提交分支按顺序调用 SCM，失败即停并保留缓冲区，禁止部分交接后再次提交。尚无设备归属变更记录。

## 实验性冷启动

仅在 --zorn-audio 构建中单独选择 `zorn_mpss_boot=1` 才会尝试启动，探测模式优先。该路径会写 SMEM、转交 DSM、上电并通过 PAS 认证复位。共用 ADSP 工作线程，在音频 GLINK 初始化后执行一次。已有入站 SMP2P 条目时拒绝接管。两份镜像和电源命令就绪后，按小米内核先加载 DTB，再交接 DSM、发送 AOP modem load_state、提交 RPMh 请求、认证 DTB、加载并认证主镜像。等待 ready 最多 5 秒，fatal 优先。日志 K80 MPSS boot step=ipcrtr-init rc=0 表示已收到就绪信号并初始化本地通道。

失败后不自动重试或强制回收已提交的资源。Iris、DDR 与音频/MPSS 共用的 APPS RSC TCS2 已串行化。r405 屏蔽该槽中断后读回触发寄存器，等待 status=1，再清理并复核空闲状态，超时保留现场并阻止共用路径再次提交。独立 ICC 带宽投票、跨客户端电源票聚合和关机回收尚未接入。元数据低地址回读已通过，PAS 尚未实际使用该地址。

## QRTR 和 SIM 状态

冷启动成功后通过独立的 GLINK 实例响应 IPCRTR OPEN，复用 Houji 的 QcomQrtr 接口和内核实现。接收缓冲按本地 QcomSdx70Baseband 的方案提供十个 0x4400 字节槽。发送队列在远端尚未提供缓冲时保留消息。QRTR services 位 1、2、3、11 分别表示 WDS、DMS、NAS、UIM。收到 HELLO 且发现 UIM 后向该端点发 Get Card Status，校验源、目的和事务号。UIM present 和 usimReady 分别为有卡和 USIM 应用就绪的槽位掩码，位 0 对应第一槽。仅解析标准 0x10 TLV。主机测试覆盖双槽、截断和异常 AID 长度。尚未收到实机响应。

NAS 0x24 查询默认端点的 Serving System，日志 registration、cs、ps 分别为注册、语音域附着和分组域附着状态，radios 的位 8 和 12 对应 LTE 和 NR。WDS 0x22 查询现有分组服务状态，不建立数据会话。三类查询独立匹配端点和事务号，从 GLINK 发出后等待 3 秒。r410 在有卡但 USIM 未就绪、NAS 空闲、搜网或注册后 PS 未附着时等待 5 秒重查。稳定状态指示可取消待重查任务。每个端点含超时最多发送三次。服务撤销后丢弃失效请求。支持处理收到的同端点状态指示，尚未主动订阅。使用本地 Houji QcomQrtr.c 模拟 NAS 公告、错源、LTE/NR 响应、超时和撤销通过，不能据此判断设备已入网。

## 离线打包和 CDC

沿用 r399 的 build.sh 与 pack.sh，在 pack-trial.py 的 --zorn-audio-adt 后增加 --zorn-mpss probe。仅指定 --zorn-mpss boot 才选择实验冷启动，省略选项则关闭。package-review.json 的 mpss_mode 与 unixnu.toml 的启动参数共同记录选择。探测只读限制针对基带，整机仍使用原持久化 Data 策略。

r401 通过现有音频 CDC 轮询输出 K80 MPSS 行，保留原有 IOLog。单生产者队列最多保存 32 行，drop 为累计溢出数。探测时关注 preflight 的 dtb、modem、dsm，smem 的 items，以及 rpmh 的 writes。预检通过不能证明基带已启动。

## r401 后的冷启动改动

DTB 和 MPSS 各自的分段复制由单独线程串行执行。复制期间由原工作线程处理音频事件和 IPCC，每次等待最多 10 ms。单镜像超出 30 秒或任一 DSP 报 fatal 时请求停止，在读块和清零块之间检查取消。同步 UFS 操作不会被强行中断，收到复制完成通知后才释放资源。此改动仅增量编译，未包含在 r401 探测包中。

## r401 实机探测和分卷修正

r401 已自动返回 Recovery，等待 BCB 清除后 misc 前 8192 字节与启动前相同。串口 SHA-256 `e41807a072d5f7f217a4846340053a17b832cdfcb46a039e52463044b586cb99`。预检 dtb=2 modem=2 dsm=0，SMEM items=c，RPMh 编码成功，XO/CX/MSS 为 3/7/6，15 次计划写入。Recovery 只读目录确认两个 b00 都位于 modemfirmware_a。r403 用 LUN 4 GPT 精确匹配两套分区，各自缓存 FAT 和扇区，文件句柄固定来源卷。ADSP 继续读 modem_a。

r402 起 MPSS 日志优先于 Wi-Fi，一次最多八条。实验冷启动若在主镜像复位前失败，按主镜像、DTB 逆序尝试关闭已初始化的 PAS 会话。只释放确认关闭的元数据。SCM 中断未完成或会话归属不明时保留现场。r408 在两份 PAS 均确认关闭、三段 DSM 全部交接成功后，先确认 AOP modem load_state 关闭，再按小米 qcom_q6v5_pas.c 的顺序归还三段 DSM。部分交接、AOP 应答未知或已尝试主镜像复位时不自动归还。电源票仍保留。此分支未经实机验证。

## 低地址元数据探测

r403 分卷读取已通过，但元数据地址越界。r405 修正 TCS2 轮询后，Iris 初始化成功、音频 st=11 err=0，MercuryPosterExtension 首次提交 rc=0。r406 新 FD 提前返回 Recovery，无 CDC 设备记录，不能判定是否执行预检。该 FD 的 DSC 和 FDF 额外包含 DarwinBoot，后续沿用 r405 的独立载荷配置。预检应同时看到 PAS 38 和 4 的 dma32=1 以及 dtb=0 modem=0 dsm=0。

r407 使用启动载荷内唯一的 DarwinBoot，串口记录 PAS 38 和 4 均 dma32=1，分别检查 1 和 45 个加载段，元数据分别为 5296 和 9264 字节。dtb=0 modem=0 dsm=0，SMEM items=c valid=0，RPMh 生成 15 条写操作，drop=0。尚未调用基带 PAS 或移交内存。

## 带宽预检

r408 复用稀疏 cmd-db 读取器，仅查询 BCM 从设备 5。按 pineapple.dtsi、pineapple.c、bcm-voter.c 和 qcom_q6v5_pas.c 的 UINT_MAX 请求计算活动态投票。rproc_ddr 路径使用 MC0 和 ACV，crypto_ddr 还经过 CE0、SN3、SN0、SH1 和 SH0。按 VCD 排序，每组末尾置 commit，单组超过当前 TCS 命令上限 4 时拒绝拆分。r408 串口记录 `icc bus=0/2/2 crypto=0/7/5 reads=472`，三项分别为返回码、资源数和组数。Recovery 前后 misc 的 8192 字节一致。

r409 在共享 TCS2 下保存每次完成的 CPU 原始投票。MC0、SH0 的平均带宽相加并限幅，峰值取大，ACV 标志按位合并。主镜像 READY 后只保留总线票，收到 handover 后恢复最新 CPU 请求。先到的 handover 会保留。部分分组已完成或硬件超时时隔离 TCS2。主机测试见 [带宽与 DSM](../tests/zorn-mpss-host.cpp)。

实机 r409 的 `icc merge=0 writes=51` 表示三处共享地址匹配，已用当时的 CPU 请求编码五组命令。探测只改快照，未向 RSC 提交这些命令。dtb、modem、dsm 均为 0，SMEM items=c valid=0，尚无远端就绪证据。串口 SHA-256 `8842e9a05855f435d0479dd94f88d30ab317b827ab29369f4a0b8362a197b866`。自动回 Recovery 后 misc 前 8192 字节与启动前一致。

## r410 离线诊断停机

仅在实验 boot 下可附加 `--mpss-stop-seconds N`，范围 1 到 3600 秒，默认不开启。参数写入 zmstop 和 package-review.json。READY 后启动计时，与 IPCRTR 能否打开无关。r410、r411 到期由 ADSP 工作线程停止路由，按 pineapple.dtsi 的 master-kernel 位 0 请求停止，等待 slave-kernel 位 3 最多 5 秒，并清除请求。旧 ACK、fatal、超时或归属不明均不进入 PAS 关闭。

收到 ACK 后按小米 qcom_q6v5_pas.c 先申请认证带宽，关闭 PAS 4、38，清理元数据，恢复 CPU 带宽，关闭 AOP load_state，最后归还 DSM。中途失败停止后续步骤，记录 `K80 MPSS stop step`。未接入紧急复位回调。CX、MSS 电源票仍保留。仅做 arm64e 增量编译和模拟顺序测试，未在设备上启动或停止基带。

[QMI 主机测试](../tests/zorn-mpss-qmi.cpp) 链接本地 UniXNU-houji 的 kernel/overlay/iokit/Kernel/houji-ufs-root/battery/QcomQrtr.c，覆盖搜网重查上限、服务换端口、状态指示和 USIM 延迟就绪。

## r411 服务定位和 IPA

Recovery 只读读取 K80 固件卷的服务注册表。modemfirmware_a 的 modemr.jsn、modemuo.jsn 对应 modem 的 root_pd、oem_pd（实例 180），modem_a 的 adspr、adsps、adspua、battmgr 对应 ADSP 的 root、sensor、audio、charger（实例 74）。未启动的 CDSP 不加入。沿用 Houji QcomQrtr 的服务定位器，IPCRTR 建链后在 0x4001 注册服务 0x40，版本和实例合并值 0x101。仅对 HELLO 对端送至本地节点的完整请求应答。主机模拟覆盖六个 tms/servreg 域、GPS、OEM、音频、未知服务、错误目的节点和 BYE 清队。

pineapple.dtsi 和 data/ipa.dtsi 为 AP、MPSS 两端定义 ipa SMP2P 项。冷启动创建出站项并保持初值，不虚报时钟状态。入站只记录变化。按小米 ipa_qmi.c 发现服务 49、实例 2、版本 1，独立记录端点和撤销，不占用低 32 位的服务掩码。尚未发 INIT_DRIVER 或声明 IPA 就绪。

IPA 5.5 使用 modem_a 的 ipa_fws，PAS 15，目标为 ipa_gsi_mem（0x9b090000，0xa000 字节）。通过现有 QcomMdt 读取 K80 原厂 b00 的加载头，得到三个可重定位段，跨度 36864，元数据 4204 字节。探测模式复用 FAT 和 MDT 布局检查，并从 cmd-db 读取 IP0 的时钟单位和 VCD。此路径不映射 IPA 寄存器、不写 GSI 内存、不申请 IP0 时钟。冷启动与 probe 分支互斥。

### r411 实机冷启动

`boot.img` 的 SHA-256 为 `699c2a340296d105ce0abc8c0e0495c0efb4cc5d51449f49e602067b6f194769`。仅临时引导，参数为 `--zorn-mpss boot --mpss-stop-seconds 30` 和 r407 的配套 FD。IP0 地址 0x50038，单位 40 kHz，VCD 7。带宽 Crypto 和 Off 提交均 rc=0，三段 DSM 移交通过，SMEM items 从 c 到 1f，slave 从 4 到 6，IPCRTR up=1，servloc first reply queued。未收到 UIM/NAS/WDS 服务可用的日志。READY 后请求停止，slave 从 0x106 到 0x10e，首次 PAS 4 SHUTDOWN 返回 x0=0xffcfffb8、x1=0，stop-pas rc=-5 dsm=2。未自动归还 DSM。后续出现 GPUERR 和 SpringBoard 提交错误，原因待定。

### r412 关闭流程

小米 qcom_q6v5_pas.c 的 pineapple_mpss_resource.free_after_auth_reset 开启 retry_shutdown。对收到停机确认后的主镜像 PAS 4，采用 qcom_scm_pas_shutdown_retry 的 100 ms 间隔和最多 50 次重试，另限 5 秒。中断未完成不重试。DTB 和复位前清理仍是单次调用。优先查询 QRTR SSCTL 43、实例 0x12、版本 2，发 0x21 等待响应及 ready 指示或 SMP2P 位 7。无有效应答时沿用 SMP2P 位 0 请求、位 3 确认。关闭前汇总服务公告编号、收发计数和定位应答数，不记录载荷。

### r412 至 r415 只读 RMTFS

r412 只有服务 43、66。SSCTL 接受请求后 slave=0x107，未收到停机就绪。蜂窝服务未出现时改走 SMP2P。r413 主镜像复位 rc=-3 后异步出现 READY。现在只要尝试过主镜像复位，就在首次观察到 READY 后安排停机。复位报错时不开放路由。

在实验 boot 上附加 `--mpss-stop-seconds 30 --mpss-rmtfs-readonly --omit-keepsyms`，同时指定配套的 `--mpss-dma-fd`。r414 未采到设备串口。r415 使用 ZORN_RMTFS_WINDOW=1，FD SHA-256 为 `60bb96a0d694d3b103678533b80edb9e86d55d48c7d374ad31663ef7d5c3436d`。UEFI 合并相邻预留描述符，0xd35f0000 起 4 MiB 用于 RMTFS，末尾另留 64 KiB 给 PAS。默认 FD 不开启共享区。

内核先核对 LUN 5 的 GPT 和固定范围，再将 modemst1、modemst2、fsc、fsg 读入设备内私有快照。只向 MPSS 边上的 QRTR 节点提供服务 14 版本 1。先校验全部扇区向量，再向共享区复制。写请求返回失败，日志不含文件内容。断线清除绑定。测试见 [RMTFS](../tests/zorn-mpss-rmtfs.cpp) 和 [QRTR](../tests/zorn-mpss-qmi.cpp)。

r415 临时引导 `81a09c346252d1d9dd76f35e62f1eaff85d5fa84b5176e27a036f782acfc35f2`。共享成功，READY、handover、IPCRTR 均正常。QRTR rx=6 tx=6，定位回复 3，公告仍为 43、66，RMTFS 请求 0。SMP2P 应答 slave=10e，PAS 4 首次失败后第二次成功，PAS 38 一次成功。带宽恢复、DSM 回收、共享区归还和清零均成功。

### r416 早期 QMI 服务

仅在只读 RMTFS 模式下，参照小米 msm_memshare.c、heap_mem_ext_v01.c 和 ipa_qmi.c 发布 52 和 49 的实例 1、版本 1。memshare 对板上配置为零的客户端 0、2 返回零，其他已知客户端无预留内存，拒绝分配和释放。IPA 接收注册和驱动初始化通知，只回复收据，不发送 INIT_MODEM_DRIVER 或 INIT_COMPLETE。统计 GLINK 未处理 OPEN、丢包、队列和定位未命中数。复位报错后立即清除私有快照，保留映射供延迟 READY 后成功停机时清零。

r416 在主镜像认证后、复位前报 modem-load rc=-12。PAS 4 和 38 各一次关闭成功，load_state 关闭，DSM 和 RMTFS 均已回收。该次未进入 QRTR，不能作为新服务验证。

### r417 分窗口加载

主镜像原先要求单次映射整个 244 MiB 的保留区。r417 限制为一次映射 4 MiB，仍按 MDT 校验范围和 256 KiB 缓冲块复制。切换窗口前解除旧映射。DTB 和 ADSP 保持原加载方式。新增线程、映射、缓冲分配失败日志，r416 的具体失败点仍不确定。[窗口测试](../tests/zorn-mpss-window.cpp) 覆盖跨边界写入、清零和映射失败。

r417 临时引导 `d42a33686e992c990807509aa104ee288e38691c7fbcbbca525e68a120a16125`。分窗口加载后 READY 和 handover 均成功。QRTR rx=6 tx=8，GLINK 未识别 OPEN 一次，无丢包和积压，定位 3 次中 2 次返回空列表。IPA、memshare 和 RMTFS 均无请求。仅服务 43、66。SMP2P 应答 10e，PAS 4 第二次成功，PAS 38 一次成功，DSM 和 RMTFS 回收成功。

### r418 路由

按 K80 net/qrtr/af_qrtr.c 的 qrtr_send_resume_tx 修正需要确认的 DATA 回复。RESUME_TX 使用接收端作为流控键并交换报头端点。DEL_CLIENT 释放对应文件端口和 IPA 订阅。路由日志仅输出预定义类别。channel 从 1 起按 DS、DATA40_CNTL、DATA1、DATA4、DATA11、QMC_DMA_LINE、QMC_CMA_LINE、DIAG、DIAG_CNTL 排列。kinds 的位 1 至 7 依次是 tms/servreg、gps/gps_service、oempd/srv1、avs/audio、tms/pdr_enabled、kernel/elf_loader、wlan/fw。类别 0 表示未匹配，不回显远端字符串。分类参考 [Linux 的域映射表](https://github.com/torvalds/linux/blob/master/drivers/soc/qcom/qcom_pd_mapper.c)，不额外宣告未核实的域。

r418 临时引导 `273782f0e041ce34ab79d0c8ec328990db6ed059121041ac75e7f188efc8b9d5`。READY 后 IPCRTR 正常，仍只见 43、66。route channel=0 kinds=23 resume=0 unrouted=0。一次 OPEN 未匹配，三次定位分类为一种已知命中 tms/servreg、一种已知未命中 tms/pdr_enabled 和一种未知未命中。尚不能判定未命中导致基带业务未启动。无 memshare、IPA、RMTFS 请求。未触发 RESUME_TX，流控改动仅有主机模拟证据。停机结果同 r417。

r418 CDC SHA-256 为 `30ae97e5ff44d9609cdaacaa8e60dd7658f7cf6a4909cb5606cba35ec4bb63b6`。r415 至 r418 均自动回到 Recovery，misc 8192 字节与各轮启动前一致。回读核对两份 modem、四份 ADSP 和一份 CDSP 原厂 JSN 均未声明 tms/pdr_enabled，保持空列表。r418 未见 GPUERR，但 MercuryPosterExtension 首次 method 17 提交失败且纹理上传失败，后续提交成功。未确认与 MPSS 有关。

### r419 至 r421 卡槽、搜网和基带域状态

r419 只在控制消息中识别出未命中项 tms/pddump_disabled 和通道 SSM_RTR_MODEM_APPS。原厂七份 JSN 均不声明 tms/pddump_disabled 或 tms/pdr_enabled。r420 起恢复固定分类，channel=10 和 kinds 位 8 对应这两项，不记录远端字符串。未实现 SSM 安全服务，不模拟其应答。

r420 保留 UIM 0x2f 和 NAS 0x24，增加 UIM 0x47 物理卡槽查询，解析 0x48 通知。仅输出有卡、活动和未知槽位掩码，跳过 ICCID。NAS 在线并已发出 Serving System 查询后，在只读 RMTFS 实验配置下每次冷启动最多发一次 0x21，网络类型掩码 0x14（LTE、NR），最长等 20 秒且不延长停机时间。只统计网络条目，不选择运营商、不发注册或数据连接请求。消息定义见 libqmi 的 [UIM](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-uim.json) 和 [NAS](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-nas.json)。同一配置增加 [TFTP](https://github.com/linux-msm/tqftpserv) 请求探测，服务 4096 版本 1，仅返回文件不存在或拒绝访问，无文件系统后端。r420 仍只有 43/66，TFTP 和 RMTFS 请求均为 0，scanSent=0。

r421 参照 K80 pdr_interface.c 和 pdr_internal.h，通过 66 实例 180 版本 1 监听原厂 modem root_pd、oem_pd，编号 0、1。0x20 监听，0x22 通知按路径匹配后 0x23 确认。不发重启请求。状态 0x1fffffff 表示 UP，0x0fffffff 表示 DOWN。

r421 首轮无 CDC，复用同一镜像重启后收到两个订阅响应，root_pd 为 0x1fffffff（UP），oem_pd 为 0x7fffffff（UNINIT）。这只反映两域的状态，尚不能推断 OEM 域是否阻塞 UIM。unrouted=2 是通用路由器未命中本地服务的计数，两份响应均在客户端处理成功。未收到 UIM 或 NAS。

r422 仅构建，参照小米内核 qcom_sysmon.c 和 qcom_q6v5_pas.c 增加 SSCTL AFTER_POWERUP。仅当 ADSP 已 READY、未 fatal 且链路未断时发送 adsp 事件 0x25。明确失败才尝试旧版 0x23，超时不重发。r423 合入这项改动。

### r424 UIM 事件

r423 串口止于早期 GPU seq=8，未取得基带记录。Recovery 回读 misc 前 8192 字节与启动前一致。

r424 先用独立客户端发送 UIM Register Events 0x2e，再查询逻辑卡和物理卡槽，不等待订阅应答。按 [libqmi 事件掩码](https://github.com/linux-mobile-broadband/libqmi/blob/main/src/libqmi-glib/qmi-enums-uim.h) 请求 0x11，接收 0x32 和 0x48。订阅应答记录返回掩码，缺失记为 0xffffffff。通知不结束在途事务，稳定状态只取消对应的延时轮询。主机模拟覆盖截短掩码、订阅应答前到达的卡槽通知、卡状态查询中及等待重查时到达的就绪通知。

r424 临时引导 `8e75c9131d9a36655092725501eab003c9a65a5b2d684155b29ab23f2ed11d8d`。SSCTL 接受 ADSP AFTER_POWERUP（event=25 result=0 error=0），root_pd UP、oem_pd UNINIT，30 秒内仍仅见 43/66。rx=11 tx=11 bad=0，定位应答 3，TFTP、RMTFS、IPA 请求均为零，scanSent=0。SMP2P 10e，PAS 4 第二次、38 首次成功，RMTFS reclaim=0、stop-dsm rc=0。没有实机 UIM 订阅或 NAS 搜网结果。

### r425 客户端路由统计

r424 的 unrouted=4 包含两个域响应及一次 ADSP 事件响应，第四包类型未知。新统计在共享 QRTR 服务端分发之后区分客户端已处理的包（handled）及其余包（other）。每次建链只对前四个 other 记录服务号、消息类型和消息号。未知客户端或无效头使用占位值，不记录载荷。主机模拟覆盖 SSCTL 旧版回退、错配消息和未知端口。

### r426 GLINK 远端 OPEN

小米内核 drivers/rpmsg/qcom_glink_native.c 的 qcom_glink_rx_open 在 rpmsg_register_device 前发 OPEN_ACK。原共享编解码器只对已绑定的通道确认。MPSS 实验构建通过环境变量 `ZORN_MPSS_GLINK_SOURCE` 指向 [Houji QcomGlink.c](https://github.com/lonzzi/UniXNU-houji/blob/98bc0960f96076de8e8d16efcfb0c0603b166b85/kernel/overlay/iokit/Kernel/houji-ufs-root/battery/QcomGlink.c)。[构建脚本](../scripts/build-zorn-audio.py) 核对源码摘要和接口头，生成仅 MPSS 使用的轮询函数。ADSP 和 PMIC 继续使用原对象。不设置该变量时沿用原路径。

仅确认带终止符的完整 SSM_RTR_MODEM_APPS OPEN，不创建本地端点，不发送反向 OPEN 或接收意图，不处理服务载荷。[FIFO 测试](../tests/zorn-mpss-glink.c) 以生成的 ZornMpssGlink.c 和原 QcomGlink.c 链接，覆盖发送空间不足、重试、精确匹配和原轮询行为。unknown 仍包括未绑定的通道，实际发出确认以 GLINK passive 的 ack 计数为准。

r426 临时引导 `a94d73ef5efecdb4ac60e7e1417ff62c867fbddcdbf653e3669010f1a3bff25c`。channel=10 ack=1，未见随后新增服务。handled=3 other=1，第四包确认是来自 SSCTL 的 0x25 通知（type=4）。两域状态、文件请求、服务列表和回收情况与 r424 相同。

### r427 K80 系统健康监测

pineapple_GKI.config 启用 MSM_SYSTEM_HEALTH_MONITOR，pineapple.dtsi 的 health_monitor 指向 modem_pas，名称为 msm_mpss。按小米内核 system_health_monitor.c 和 system_health_monitor_v01.c，在只读 RMTFS 模式下发布服务 60 版本 1 实例 0。只对已连通基带的匹配名称接受 0x20 注册，队列清空后发一次 0x21 通知，0x22 完成报告只接受原端口。无超时重启，不延长 30 秒窗口。SSCTL 0x25 通知独立计数，不完成请求。主机测试覆盖注册名称、异端口报告、单次检查、链路关闭和 SSCTL 通知。

r427 临时引导 `69b65797d3b715a4caed51257ca3152b5b7cf877264e24dd171e41b5082e6866`。handled=4 other=0，SSCTL indications=1，未收到健康监测注册，未发送检查。仍只见 SSCTL 和 SERVREG。SMP2P 10e，PAS 4 第二次、38 首次、DSM 及只读共享区回收均成功。

### r428 IPA 过滤表

小米 data/ipa.dtsi 在 ipa_smmu_ap 指定 qcom,ipa-q6-smem-size 为 45056。与 [Linux IPA 5.5 配置](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/data/ipa_data-v5.5.c) 一致。[ipa_mem.c](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/ipa_mem.c) 使用主机 1、SMEM_IPA_FILTER_TABLE 497。K80 的 IMEM 映射地址不同，不套用通用配置。

只在 zmro=1 的冷启动中，在硬件互斥锁内为 AP 和基带的私有分区预留 497。扣除远端 SMP2P 与 GLINK FIFO 所需空间，现有表必须等长且对齐，不清除其内容。分配失败在 PAS 复位前返回。SMEM 按平台约定保留至整机复位。本步未建立 IPA IOMMU 映射，未提交时钟、启动 IPA 或宣告数据面就绪。[主机测试](../tests/zorn-mpss-ipa-smem.cpp)

r428 临时引导 `9c00e49b553e1f7a33de5030f99d64f975524a40f9b88dfe3d99a714db3214cf`。ipa table rc=0 new=1 free=445992，随后 SMP2P、GLINK、IPCRTR 均正常。仅发布 43、66，handled=4 other=0。健康监测、IPA、文件服务均无请求。未发搜网。停机 slave=10e，PAS 4 第二次、38 首次成功，RMTFS reclaim=0、stop-dsm rc=0。

### r429 IPA 电源预计算与元数据

保留 FD415 和主镜像槽，原 DTB 槽分为两个独立 16 KiB 页。低地址 DMA 预检与只读 RMTFS 冷启动在两份 MPSS 元数据驻留时准备 IPA 元数据，回读后只清空其自己的页。暂不执行 PAS 15、IPA 寄存器访问或 GSI 固件段写入。IPA 预检失败会记录错误，既有 MPSS 启动不依赖该预检。

| PAS | 镜像 | 元数据起始 | 容量 |
| --- | --- | --- | --- |
| 38 | modem_dtb | 0xd39f0000 | 16 KiB |
| 15 | ipa_fws | 0xd39f4000 | 16 KiB |
| 4 | modem | 0xd39f8000 | 32 KiB |

参考 [SM8650 设备树](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/sm8650.dtsi) 与 [IPA 5.5](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/data/ipa_data-v5.5.c) 的 120 MHz、平均 600 MB/s、峰值 1.9 GB/s，用小米 pineapple.c 的节点与 bcm-voter.c、clk-rpmh.c 的编码规则预计算。IP0 单位 40 kHz 时预期 0x60000bb8。配置链路 SH1、CN0 使用 enable_mask，内存链路经过 SN3、SN0、SH1、SH0、MC0、ACV。此计划只用于预检。启用前须合并 IPA、PIL、CPU 对相同资源的请求，并保留 CN0 的 keepalive。测试见[主机模型](../tests/zorn-mpss-host.cpp)。

### r430–431 IPA 时钟和能力寄存器

r430 仅构建。r431 合入相同的电源流程。只读 RMTFS 冷启动要求 IP0 与实测地址 0x50038、单位 40 kHz、VCD 7 一致才启用 IPA 计划，其余沿用 PIL 计划。将 CE0、CN0 和六个共享 BCM 按 VCD 排序，重建各批的提交位。平均带宽饱和相加，峰值取最大，ACV、SH1、CN0 合并使能位。CPU 变频保留自己的提交边界，按最新已完成投票回落。模式 2 为加载，1 为等待交接，3 为仅保留 IPA 与 CPU，0 为释放并保留 CPU 及 SN0、CN0 的最低请求。

CX、MSS 投票后且 DTB 复位前通过 TCS2 请求 120 MHz。停机时先恢复加载带宽，关闭 MPSS PAS 后再撤 IP0 和互连请求。超时或跨 VCD 部分成功后隔离 TCS2。未确认释放时保留较高投票。时钟请求完成只表示 RPMh 接受该请求。

r431 按 K80 data/ipa.dtsi 在 0x03e00000 加 0x140000，只映射 0x03f40000 的首个 16 KiB 页。对照 [IPA 5.5 寄存器](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/reg/ipa_reg-v5.5.c)、[端点配置](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/ipa_endpoint.c) 和 [共享内存配置](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/ipa_mem.c)，读取 FLAVOR_0 与 SHARED_MEM_SIZE。ref 仅检查端点编号范围和 Linux 表的尾部 0x4fe8，不能证明通道已分配。未写 IPA 寄存器、未提交 PAS 15、未映射 GSI、未宣告 INIT_COMPLETE。

r431 临时引导 `35da9f811d177ce37f658d13ab88d51418e75532fd92b509587fbe8a445a92fa`，起温 35.7°C。三份元数据通过回读，IP0=0x60000bb8，fabric=8/6。实测 tx=16 rx=16+20 offset=0 size=0x5000，交接模式 3 成功。root_pd UP、oem_pd UNINIT，仍仅 43 和 66，文件服务无请求，scanSent=0。停机恢复模式 2，PAS 4 第二次、38 首次成功，IP0 释放、模式 0、DSM 和 RMTFS 回收成功，Recovery 回读一致。

### r432–433 IPA 地址规划与时钟查询

r432 仅构建。复用 [Iris 的 APPS SMMU 选择器](../native/video/platform/Sm8650AppsSmmuPlan.h)，单域模式仍让视频流共用一个上下文。IPA 使用独立的 AP 0x4a0 和 UC 0x4a2，检查两个空闲匹配项及两个不同的候选上下文。只读 0x15000000 起的首个 MiB，快照不预留资源。安装映射前仍须与其他客户端串行化，重新核对流、上下文及 ASID。

此轮按通用 data/ipa.dtsi 记录 AP 的 IMEM 恒等映射范围为 0x146a8000 起 8 KiB，板级覆盖值见 r492。SMEM 497 按 4 KiB 向外对齐，仅当完整页都在 AP 与基带私有分区内才输出计划。首尾可能覆盖邻接对象，须先确认访问范围。两段均在动态 IOVA 池 [0x20000000, 0x40000000) 外。不写 SMMU，不启动 DMA。

r433 参考 [SM8650 设备树](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/sm8650.dtsi) 和小米内核 ipa_smp2p_notify。收到入站 ipa 位 0，且 IP0 和互连投票已确认时，先发布出站位 1，再发布有效位 0。每次状态改变才触发门铃，已有效则不重复。入站位 1 不触发应答。不会从本地缺少投票推断全局时钟关闭。

r433 实测可选上下文 67、65，SMEM 占 12 页。未见入站 ipa 或时钟应答。IPCRTR 仅发布 43、66，scanSent=0。停机、资源回收成功，Recovery 补读 misc 前 8192 字节一致。

### r434 对齐 SMEM 与构建未启用的 AP 页表

按小米内核 drivers/soc/qcom/smem.c 的 padding_hdr，在新建 497 时将数据起点对齐至 4096 字节，保留原始长度 45056。先检查剩余空间可容纳填充和远端对象，持锁完成初始化后最后更新空闲游标。已有未对齐对象保持原样，跳过页表构建。

复用 UniXNU kits/ArmSmmu4K，仅为 AP 准备 IMEM 两页和 SMEM 十一页，恒等地址、读写、禁止执行。两段使用外部共享、普通非缓存属性，实际启用前须核对平台内存属性。临时池最多六页，构建后直接释放，不写 TTBR，不为 UC 复制 AP 映射。[SMEM 测试](../tests/zorn-mpss-ipa-smem.cpp) 链接 Houji QcomSmem.c。[页表测试](../tests/zorn-mpss-ipa-dma.cpp) 使用同一套件的独立描述符审计，检查跨 2 MiB 边界和额外映射。

r434 临时引导起温 28.4°C，inactive rc=0 tables=5 leaves=13，SMEM 11 页。随后 items=e、slave=0，未出现远端 SMP2P，READY 超时 -60。未取得基带正常关停证据。不能从 AP 读取成功推断远端支持 padding_hdr。

### r435 标准 SMEM 与 NAS 漫游状态

恢复 r433 的 qcom_smem_alloc，未对齐表不交给页表构建器。只读 RMTFS 的打包和运行时窗口同步为 30–180 秒，保留低地址 FD 与看门狗。参照 UniXNU QcomSdx70Baseband 的 XiguaMpssBoot.cpp 在 IPA 引导前等待蜂窝服务的流程，先用 90 秒观察。按 [NAS 服务定义](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-nas.json) 与 [漫游枚举](https://github.com/linux-mobile-broadband/libqmi/blob/main/src/libqmi-glib/qmi-enums-nas.h)，0x24 的 TLV 0x10 为 0 表示漫游、1 表示本地。缺失、重复或非法值均报告 2。仍未主动建立会话。

r435 起温 32.0°C，READY、handover、IPCRTR 恢复，只有 SSCTL 和 SERVREG。90 秒停机期限前出现 fatal class=other，slave=107，stop-request -16，未强行回收。没有发送 SSCTL 停机请求。

### r436 故障定位、信号与双域预检

SMEM 421 只报告受限的源码文件名和固定关键词位图，不输出原文。NAS 0x24 已注册后走 0x4f Get Signal Info，读取 LTE 0x14 和 NR 0x17 的有符号 RSRP，0 表示无有效值。主动扫描须先收到有效且未注册的状态。

按小米内核 drivers/net/ipa/ipa_mem.c 的 ipa_smem_init，保留 497 的准确偏移，单独对页表范围向外取整，跨出私有分区即拒绝。未启用的 AP 表包括整页边界，UC 使用独立空根，调用 ArmSmmu4KLiveAudit。以 ArmSmmu4KCheckFaultedStreams 检查两条流的初始策略，写回调拒绝全部写入。未激活映射。

r436 起温 34.2°C，slots=9/10、S2CR 均为 0x20000，streams=0/0。AP 表 5 页、14 个叶子。基带握手后 SMEM 421 指向 dog_hal_common.c，classes=a00000（dog、init），slave=107。停机计时到期前已故障。与 [Trogdor k97–98 记录](https://github.com/chiba233/Trogdor-ipadOS/blob/main/docs/hardware-tests.md) 的初始化超时相似。此项对比不能证明 K80 的故障成因。

### r437 RMTFS 节点绑定

QRTR 节点 0 是有效的基带地址。未绑定和 BYE 后用 QCOM_QRTR_NODE_BROADCAST 表示，不再用 0。请求仍须匹配接收 HELLO 的物理链路、远端节点及已打开文件的客户端端口。主机测试覆盖节点 0 在 HELLO 前、后和 BYE 后的打开请求，以及回复目的节点。保持只读，不记录请求载荷。

r437 起温 35.7°C，确认 node=0，首次统计到 RMTFS requests=3 rejected=1 replies=3。仍仅 43/66，slave=107。drop=6，不能据此断言是写请求或哪个文件被拒绝。

### r438 文件服务诊断

恢复 30 秒窗口。串口缓冲从 32 条扩至 128 条。仅统计前八个请求和前三次拒绝，op 为 [RMTFS 消息号](https://github.com/linux-msm/rmtfs/blob/master/qmi_rmtfs.qmi)，file 为快照编号（4 表示未匹配），reason 对应 [Failure](../drivers/ZornAudio/ZornMpssRmtfs.h)。不打印路径、物理地址、扇区或内容。

r438 恢复 30 秒，node=0。文件 0、1 的 OPEN 成功，随后 ALLOC_BUFF 因调用者检查被拒绝，紧接着 rmts_api.c fatal。没有日志丢失。

### r439 共享缓冲区申请

按 [linux-msm/rmtfs](https://github.com/linux-msm/rmtfs/blob/master/rmtfs.c) 的 ALLOC_BUFF 分支，验证 caller_id 字段宽度，不将其当作文件描述符。只对已绑定基带节点返回既有的 4 MiB 窗口，拒绝零长度和超长请求。OPEN、CLOSE、IOVEC 和 GET_DEV_ERROR 保留原有文件、端口和范围检查。MPSS 冷启动时略过合成滑屏，保留 CDC 消费者。

r439 缓冲区申请成功，接下来的 IOVEC 仍因调用者检查被拒，随即 fs_rmts_pm.c fatal。无证据表明此时已完成扇区读取。

### r440 同节点跨端口 I/O

对齐 [linux-msm/rmtfs 的 storage_get](https://github.com/linux-msm/rmtfs/blob/master/storage.c)，通过已握手的节点与已打开的文件 ID 处理读请求和错误查询，保留 CLOSE 与 DEL_CLIENT 的端口归属。测试覆盖跨端口读取、未打开 ID、超出共享区、无效尾向量、写拒绝和关闭后重读。

[主机模型](../tests/zorn-mpss-host.cpp) 还按 SM8650 GSI AP EE 的状态、HW_PARAM_2 与 HW_PARAM_4 检查参考通道及四对环占用，认证前不读寄存器，未接入实机 GSI。

### IPA 双域主机模型

[地址布局](../drivers/ZornAudio/ZornMpssIpaDma.h) 为 AP 保留最多 7 个表页，UC 根表另占 1 页，之后为 40 KiB 传输环和事件环。环用正常回写属性，IOVA 从 0x20000000 开始。测试以实际 ID0/ID2 和 36 位输出构建两套上下文，分别验证 AP 24 个叶子与 UC 空映射。[路由模型](../tests/zorn-mpss-ipa-routes.cpp) 链接 UniXNU kits/ArmSmmu4K 下的 ArmSmmu4K、Context、Program、Live、Streams 实现，覆盖正常接入与停止、已有冲突流、第二条流写失败、运行中被其他上下文接管。预检失败不写寄存器，尝试写入后的未知状态保留资源。尚未在真机安装这些路由。

r440 跨端口 I/O 仍报 reason=4，fs_rmts_pm.c fatal，说明只放宽请求端口判断不足。

### r441 节点级文件生命周期

参照 [rmtfs_del_client](https://github.com/linux-msm/rmtfs/blob/master/rmtfs.c) 和 [storage_open](https://github.com/linux-msm/rmtfs/blob/master/storage.c)，短期 QRTR 客户端删除不等于文件关闭。OPEN 在同一节点重复打开同一快照返回同一 ID，显式 CLOSE、BYE、链路重建或换节点时释放。保留端口有效性和远端节点检查，拒绝未打开或越界的 ID。del 是会话内收到的远端 DEL_CLIENT 数，和具体文件没有一一对应关系。

r441 的 6 个请求全部成功，前三次 IOVEC 分别读取文件 0、1、1。发现 UIM、DMS、NAS、WDS 和 IPA（端口 31）。UIM present=1、usimReady=1。NAS 从搜索转为未注册，首次扫描错误 25，WDS 状态 1。

### r442–443 射频状态

按 [libqmi DMS 定义](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-dms.json) 查询工作模式。r442 发现工作模式 3，卡在位但 USIM 未就绪。r443 读取离线原因和硬件限制，二者均为 0。请求 ONLINE 返回 [错误 60](https://github.com/linux-mobile-broadband/libqmi/blob/main/src/libqmi-glib/qmi-errors.h)，后续读取仍为离线。三轮均在 SSCTL 发出后未观察到确认或 PAS 关闭完成，均已回到 Recovery，misc 前 8192 字节一致。未请求数据会话。

### r444–446 APPS SMMU 上下文选择

r444 将主机模型的 ID1 误用于硬件，未通过检查。r445 用本机 USB 驱动已验证的 0x60000047，CB67 对应 INTID 429，注册返回 5。r446 按 pineapple 中断数组选择 CB60–65 范围的空闲上下文，分别在 65、64、63、62、61 观察到路由读回不匹配。均未写入翻译表寄存器或提交 PAS 15。r445 已有 USIM 就绪和主 GW 绑定，DMS ONLINE 仍返回 60。r446 USIM 状态 1，主 GW 0xffff。三轮均回到 Recovery，misc 前 8192 字节一致。r445、446 停机读到 slave=10e，未观察到 PAS 回收结果。

[IPA 配置](../drivers/ZornAudio/ZornMpssIpaOwner.inc) 和 Iris 共享选取与安装上下文的互斥区。主机验证包括中断不可用时排除对应上下文、GSI 事件环和通道分配、超时保留、释放、命令内存和 [IPA 5.5 初始化消息](../drivers/ZornAudio/ZornMpssIpaQmi.h)。消息编码借用 UniXNU QcomBaseband 的 coachz_ipa_qmi.h，布局依据 [ipa_data-v5.5.c](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/data/ipa_data-v5.5.c)。测试工具需添加 UniXNU/drivers/QcomBaseband/ipa 头文件路径。编码测试不代表已发出 INIT_DRIVER。

### r447 IPA 固件加载

在启动 CPU 上注册 APPS SMMU 故障中断后，CB65/64 和流槽 9/10 安装成功，未报告故障。PAS 15 接受镜像头，拷贝前映射失败，未启动 MPSS。PAS 15、38、双域、DSM、时钟和 RMTFS 已撤销或回收，Recovery 的 misc 前 8192 字节一致。r448 按 16 KiB 页映射，写入仍限于设备树声明的 0xa000 字节，尾页上方是 GPU 保留区。

### r457–459 固件认证和数据端口

r455 的 0x9b080000 + 0x1a000 映射仍被拒绝。ZAP 对包含 GPU 微码的 16 KiB 页独占，覆盖 IPA 的最后 8 KiB。r457 起单独映射 IPA 前 32 KiB，后 8 KiB 由 [ZAP 持有者](../native/ios26/ZornGen7ZapOwner26.cpp) 在既有映射内按界限代写，复制结束立即关闭。GPU 微码区域、独占检查、封存规则均保留。AP/UC 路由在同一配置锁内选取并安装。r457 实测 PAS 15 认证复位通过，GSI STATUS=1，初次读 ERROR_LOG 非零，尚未配置通道。停机 PAS 15 和双域回收成功。

r458 对照 [Linux gsi_setup](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/gsi.c) 初始化 AP 中断掩码和 ERROR_LOG。实测 global=0，错误日志初值 0x62fedc19，初始化后 4 对通道及事件环配置完成、两组命令完成、IPA firmware=0，INIT_DRIVER accepted=1。收到一次微控制器完成通知，未确认订阅。r457、458 回 Recovery，misc 全部 8192 字节一致。

r459 支持额外的布尔订阅字段，实测 0x20 请求 8 字节、0x35 请求 4 字节，INIT_COMPLETE sent=1。依据 [IPA 5.5 端点定义](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/data/ipa_data-v5.5.c) 和 UniXNU QcomBaseband 的 coachz_bb_data.h，DPM Open Port 传入端点 2/23，WDA 确认 Raw IP、上下行 QMAPv5，WDS 0xa2 绑定 mux 1 成功。0x27 配置与 0x23 过滤规则请求尚未实现。USIM 就绪，DMS 离线 3、ONLINE 错误 60，NAS 未注册，未发 WDS Start。此后才出现只读 RMTFS 拒绝写入，不能据此推断离线原因。

### 数据链路候选

WDS Start 和 [Get Current Settings](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-wds.json) 沿用绑定客户端。启动须 SIM 就绪、NAS 注册、PS 附着、明确非漫游且 IPA 握手完成。AP 数据环使用每方向 8 个 8 KiB 缓冲，独立 UC 空域。主机测试 zorn-mpss-packets.cpp 覆盖 1100 次双向循环及异常指针，zorn-mpss-ipa-dma.cpp 审计 AP 58 个叶子。pdp_ip0 适配基于 UniXNU QcomBaseband 的 coachz_bb_pdp.cpp，当前仅配置 IPv4 点对点接口，未设置系统默认路由和 DNS。未验证蜂窝网页访问。

只读 RMTFS 默认拒绝写请求。额外指定 --mpss-rmtfs-shadow 时，要求只读后端和限定时长，zmro=2 允许 MPSS 在本次启动读写已载入的内存快照。IOVEC 整体验证后按对齐的 32 位读取共享区，快照停机清零，不写存储，不导出文件内容。

r459、460 均自动返回 Recovery，misc 前 8192 字节一致。r460 实测 shadow=1，DMS 仍离线。首次 RMTFS RAM 写请求发生于离线之后，成功返回。两轮均观察到 TFTP 写请求 8 次，读请求 0 次。

### r461 运营商配置

参考 [Fuxi TFTP 适配](https://github.com/ljhhkx529/unixnu-fuxi/blob/0645bfd3da2725fe734d49577645f67f049fd1c5/package/FuxiModemTftp.cpp) 和 [传输端口诊断](https://github.com/ljhhkx529/unixnu-fuxi/blob/0645bfd3da2725fe734d49577645f67f049fd1c5/evidence/2026-11-22-modem-tftp-diagnosis.md)，服务与传输使用不同端口。仅在 RAM 副本模式启用，/readwrite/mcfg.tmp 限 1 MiB 内存，固件读取限制于 modemfirmware_a 的 image/modem_pr/ 和 image/mcfg/。不记录文件载荷。主机测试覆盖写后读、重传、跨块读、错误来源、越界路径和删除。参照 hakios 的 dms_online 在本板 INVALID_TRANSITION 后重查，对确认离线且无硬件限制、已有 USIM 和 IPA 数据端口的会话允许一次低功耗尝试，读回低功耗再请求 ONLINE。

r461 共 8 次 WRQ 全部拒绝，0 次 RRQ。DMS 的 ONLINE 和 LOW_POWER 均返回 60，停止重复切换。Recovery 回读一致。串口到 IPA 时钟应答为止，未确认正常停机完成。r462 参考 Fuxi 将 RAM 文件名限定在 /readwrite/ 和 /only/，4 个槽各 1 MiB，传输走独立端口。拒绝日志仅保留阶段和错误码。

## r478–480 双卡订阅和射频状态

r474–477 的增量链接清单仍使用 r473 的 ZornAdspTransport 对象。改动的包含链为 ZornAdspTransport.cpp → ZornMpssQrtr.inc → ZornMpssQmi.inc，单独重编 ZornAudioProbe26 无法验证 QMI 变化。r478 起独立重编这两个对象，更新链接清单，复用 r473 其他输入，核对 FAT 各成员与看门狗 shim。

r478 修复同一客户端上 GET、SET 的响应匹配，DMS 事件订阅成功。依据 [libqmi NAS](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-nas.json)，0x33 自动选择的 0x16 需要模式和两个 16 位字段。补全后错误由 1 变为 3。DMS 0x2e 返回 60。移除不受支持的 FCC 请求。r478 自动回 Recovery，misc 前 8192 字节一致。

r479 参考 UniXNU QcomSdx70Baseband 的按订阅分配 NAS 客户端方式。DMS 0x54 使用四字节的 1，NAS 0x45 使用单字节的 0。仅绑定主订阅客户端，保留原厂网络偏好。实机两个绑定均成功，NAS 0x34 返回制式掩码 0x5c、域 2。首次 DMS 0x20 未列出可识别的无线接口。[DMS 0x2d](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-dms.json) 回复未携带 0x10、0x11，不能据旧日志的默认零值排除硬件限制。PDC 两个配置均有 active、无 pending，ONLINE 仍被拒绝。TFTP 的 kind 6 和 4 分别表示硬件与软件配置目录，kind 9 表示临时 OTA 防火墙目录。只记录分类，不输出文件内容、配置 ID 或卡标识。

r480 区分 PDC 收据与异步结果，按事务令牌核验平台和软件配置后，重新读取 DMS 0x20、0x45 和 NAS 0x4d。两次无线接口数都为 0，传统和 LTE 频段掩码为 0。扩展 LTE、NR 列表及四种 NAS 服务状态没有可解析的值，日志中的 4294967295 表示缺失或长度不符。此时才发送的 ONLINE 仍返回 60。无法由此判断物理射频器件是否故障。

r481–482 仅离线构建。WDS IPv4 接口启动成功后使用 XNU 的 RTF_IFSCOPE 添加本接口的默认路由，拆除时撤销。测试 socket 同时绑定 pdp_ip0 索引与 WDS 源地址。向 WDS 提供的 DNS 发送一次 example.com A 查询，仅接受对应问题的首条直接 A 记录，随后发送一次 HTTP GET，15 秒总时限，最多读取 1536 字节，不跟随跳转。日志只输出状态码和已读正文长度。成功判据还需双向 QMAP 完成、HTTP 2xx 和非空正文。已附着时每 5 秒刷新归属网判断，漫游、查询错误或超时撤销流量许可。尚未验证真实数据收发，也未配置系统全局 DNS 或缺省网络。

### r483 原厂对照

同机原厂 Android 主卡先报告 LTE，随后 NR_SA，非漫游，数据连接状态 2。Android 的 MPSS rpmsg 边除 IPCRTR 外还列出 DS、DATA1/2/3/4/11、LOOPBACK_CTL_MPSS、modem_apps 和 SSM_RTR_MODEM_APPS。后者在原厂也没有绑定驱动。按小米内核 qcom_glink_rx_open 的 OPEN_ACK 顺序，为上述九个完整名称确认 OPEN，不主动建立本地收发端点，不模拟业务服务。r483 重编独立的 MPSS GLINK 对象及 Transport，主机 FIFO 测试覆盖精确匹配、近似名称拒绝和 TX 满时重试。

r483 已在机主授权后从原厂系统重启到 Recovery 并临时引导。实际确认 9 条 OPEN，GLINK 丢包计数为 0。两个配置均 active，DMS 仍离线且未列出无线接口。自动返回 Recovery，misc 前 8192 字节一致。

### r484–486 诊断与 IPA 服务

r484 在首次 RMTFS 内存写成功后延迟 1 秒重读 DMS 能力，仍为零，未再次请求 ONLINE。只在快照模式提供 [DIAG QRTR 控制和数据端点](https://github.com/linux-msm/diag/blob/master/router/peripheral-qrtr.c)，按 [diag_cntl](https://github.com/linux-msm/diag/blob/master/router/diag_cntl.c) 选择启动、存储、RF、配置和呼叫管理子系统的错误与致命消息。无命令或 NV 接口，不保存消息正文、参数、散列或身份信息。收到 3 个控制包，最初要求至少 4 字节特性掩码导致没有完成协商。自动返回 Recovery，misc 回读一致。

r485 实测特性掩码为 3 字节，协商交集 0x2043，memshare 查询客户端 1，未提供动态内存。对固件 RRQ 在请求范围内预读至多 128 KiB，减少逐块从文件首簇查询。IPA 配置请求字段掩码 0xfe1，过滤规则请求为 0xb0。显式拒绝这两项后 MPSS 报 ipa_qmi_client.c fatal，无法确定哪一项导致。禁止重用此镜像。

r486 取消拒绝应答。参照 [SM8650 IPA 服务](https://github.com/LineageOS/android_kernel_oneplus_sm8650-modules/blob/e6a88aa6b1b4d202e2811daaa4eccf6e8415c253/qcom/opensource/dataipa/drivers/platform/msm/ipa/ipa_v3/ipa_qmi_service.c) 和 [Hakios ipa_host_receive](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/drivers/board/mpss.c)，在会话内保存 0x27 外设配置及 0x23 规则，按 173 字节扩展结构的偏移 168 回传 ID。收到 0x24 时处理对端安装通知。并未将上行规则编程到 IPA，也不发送本机安装完成通知。主机测试覆盖截断、9 和 64 条规则的 ID、会话清理、短掩码和预读复用。

r485 已清除私有内存快照，基带故障后停机 stop-request rc=-16。r486 确认接收外设 3 和 9 条规则，未重现 IPA fatal，USIM ready、WDS mux bound。TFTP 发出 6 个固件数据块，对端 4 次正常结束、0 次报错。DIAG 控制 2 包、数据帧 0。首次内存写前后 DMS 均未列出无线接口，ONLINE 错误 60。串口未记录最终停机结果。两轮均自动回 Recovery，misc 回读一致。

### r488–490 固件传输与无线唤醒

r487 只构建。r488 加入 DIAG 域 ID、TFTP 窗口及范围统计。原厂共享对象 484076 字节，收到 52、160、3992、4096 字节范围的 ACK，接着 183418 字节的读取没有 ACK 0。用户手动回 Recovery，misc 一致。

r489 对照 K80 af_qrtr.c 的 qrtr_send_resume_tx 和 [tqftpserv](https://github.com/linux-msm/tqftpserv/blob/master/tqftpserv.c)，每次读写分配独立传输端口。共享 QRTR 编解码器在队尾生成 RESUME_TX。旧代码先按 TFTP ACK 追加下个窗口，再修正队尾，导致修正落空。主机测试模拟第 5 个 ACK 需要恢复发送且环形队列回绕，旧版端点断言失败。修正顺序后核对全部 183418 字节通过。实机收齐 24 和 38 块的最终确认，DMS 0x20 首次给出 4 个接口，位图 0x530。初态为 5，USIM 就绪，NAS 仍为 2。未证明两个改动各自的实机影响。

r490 参考 UniXNU QcomSdx70Baseband 的 CommCenterPowerWake.inc，首次模式 5 且 USIM、无线能力、IPA 和数据端口就绪时请求临时低功耗，确认模式 1 再请求 ONLINE。仅错误 52 允许有限次重新读取后唤醒。离开初态后不再从 5 唤醒。主机测试覆盖缺失能力、瞬态错误、延迟切换和停机状态。

r490 实机读回 ONLINE，WDS 通过归属网和分组附着门控，返回有效会话句柄、IPv4、DNS 和 MTU 1400。串口有丢行，缺少最终注册行和信号强度。接着 MPSS 报 ipa_hal.c 断言，未见 pdp_ip0 启动，停机 stop-request rc=-16。r489 与 r490 均自动回 Recovery，misc 前 8192 字节一致。

### r491 IPA 数据端点

参考 [Linux ipa_setup](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/ipa_main.c) 和 [ipa_endpoint_default_route_set](https://github.com/torvalds/linux/blob/master/drivers/net/ipa/ipa_endpoint.c)，在 IPA QMI 握手之前配置 AP 端点 14、16、2、23，命令完成后启用 16 并设置异常路由。绑定 mux 后先投递下行缓冲再启动上行。仅在归属网分组附着和 WDS 设置有效时启动 pdp_ip0。原 128 KiB 池分配给下行 8×8192、上行 8×4096 和异常 4×8192 字节。异常通道只计数，停机先撤异常路由，若接收聚合仍活跃则保留映射。主机测试覆盖三个环各 1100 次完成、回绕及对齐错误。

r491 实机三个数据通道均已启动，下行 8、异常 4 个接收缓冲。NAS registration=1、ps=1、radios=0x1000、roamIndicator=1，NR RSRP −118 dBm。下一条注册报告缺少有效漫游指示。首个上行提交前 SMMU 故障中断已触发，随后 MPSS 报 ipa_hal.c 断言，未读到具体故障地址。

### r492 板级 IPA IMEM

K80 设备树 qcom/data/pineapple-ipa.dts 选择 msm-id 557，包含 pineapple-ipa.dtsi。后者先包含 ipa.dtsi，再覆盖 ipa_smmu_ap 的 qcom,additional-mapping。仅将两页恒等映射移至板级指定的 0x14683000，不保留通用地址或额外映射。主机按独立期望表审计 58 个叶页，UC 仍为空。若再发生中断，仅从已接管的上下文读取故障状态、IOVA 页号及综合征，保留现场。部分 NAS 通知缺少漫游字段时撤销放行并请求新快照，禁止按上一次状态发送。HTTP 成功响应允许首字节正文与响应头分段到达。

r492 实机注册 5G 归属网，NR RSRP −117 dBm，重查恢复了有效归属网指示。取得 WDS IPv4、网关、DNS、MTU 1400。pdp_ip0 挂载、接口作用域路由和 DNS 查询提交均成功。GSI 上行完成 1/1，接收 0，LAN 0，故障 0。NAS 接着改报 LTE，随后出现 lte_rrc_llc.c 断言。没有网页响应。r491 和 r492 停机均为 stop-request rc=-16。

### r493 普通 WAN 端点

按 [SM8650 下游 IPA_5_5 端点表](https://github.com/LineageOS/android_kernel_oneplus_sm8650-modules/blob/e6a88aa6b1b4d202e2811daaa4eccf6e8415c253/qcom/opensource/dataipa/drivers/platform/msm/ipa/ipa_v3/ipa_utils.c#L5557-L5571)，APPS_WAN_CONS 为端点 24、通道 1，23 对应通道 4 的合并接收。Q6_WAN_CONS 为 22，21 用于 NLO ACK。保持已有 GSI 通道与 QMAPv5 格式，统一修改 AP 接收端点、INIT_DRIVER、DPM 和上行状态目标。未写入基带端点寄存器。主机测试核对两个请求及接收范围。

r493 实机 23G90，临时引导，基带 READY 后 180 秒限时停机，存储写入仅在本次 RAM 快照内。串口记录 USIM ready、DMS ONLINE、NAS registration=1、ps=1、radios=0x1000、roamIndicator=1、NR RSRP −107 dBm。WDS 返回 IPv4、网关、DNS，MTU 1400。接口、路由和 DNS 请求均成功。

[网页测试](../drivers/ZornAudio/ZornMpssWeb.inc) 的 DNS 和 TCP socket 同时绑定 pdp_ip0 的接口索引和 WDS 源地址。首个上行 IP 包 57 字节，首个下行 97 字节，QMAP 扩展头存在，mux 匹配。[接收路径](../drivers/ZornAudio/ZornMpssIpaSetup.inc) 收到 6 个 IP 包时，example.com 返回 HTTP 200，已经读到 589 字节正文，GSI 发送完成 4/4，接收完成 4，畸形帧 0，SMMU 故障 0。该测试只证明绑定接口的 DNS、TCP、HTTP 数据路径，只统计首次收到的正文长度，不保存响应。随后日志记录 NR → LTE → NR 归属网附着。此次同时改动下行和状态目标，无法单独归因。

180 秒窗口结束时，TX 完成 7/7，RX 完成 5，解出 7 个 IP 包，畸形帧和 SMMU 故障均为 0。临时快照已清零。停机时收到 SMP2P 应答，PAS 首次返回 0xffffffffffcfffb8，串口随后关闭，未见最终 stop step，无法确认 PAS 重试、GSI 回收及 DSM 归还结果。r491–493 均在限时内自动回 Recovery，misc 前 8192 字节与各轮引导前完全一致。无需重复此轮流量试验。

### r494 系统数据接口

加上 `--mpss-system-data` 时，打包器要求限时的 RAM 快照引导并传入 `zmsys=1`。此模式用 en1 代替独立的 pdp_ip0 探测，关闭内核主动 HTTP 请求，en0 仍留给 Wi-Fi。参考 [Hakios cell.c](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/drivers/board/cell.c)，[链路适配层](../drivers/ZornAudio/ZornMpssEther.inc) 在本机处理 ARP 和 DHCP，向 configd 提供 WDS 分配的 IPv4、DNS、MTU，点对点网关不可达时用本地下一跳。外发只接受源地址为该会话的 IPv4，撤掉以太网头后由 IPA 发送。无线会话失效或停机时撤销接口。统计仅含协议计数和字节数，不能仅凭端口 443 的流量断定某个应用加载成功。

### r497 和 r504 系统联网

r497 的实机串口记录了 USIM、5G 归属网附着、WDS IPv4 和 MTU 1400。en1 收到 DHCP ACK，操作者在 Safari 实测网页加载成功。结束时 IPA TX 18964/18964，RX 26907，解出 99542 个 IP 包，畸形包与 SMMU 故障均为 0。计数包含系统后台流量。

r504 在创建 QRTR 链路时选定 WDS 客户端，将可选的 QMUX 端口 0x4100–0x413f 和 TFTP 传输端口 0x4200–0x42ff 分离。仅接受绑定 mux 的 WDS 客户端对该会话的状态通知。暂停时冻结转发，恢复或重配置时重新读取设置，断线或地址等参数改变时撤销接口。自动重拨尚未实现。en1 设置 IFEF_EXPENSIVE，计费标记不能保证所有后台下载都停止。优先采用 WDS 的主 DNS，缺失时读取次 DNS。若网关兼作 DNS，另选本机 ARP 下一跳，让 DNS 仍可经 IPA 到达。
