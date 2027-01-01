// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the ADSP worker after IPA setup. Reuse its APPS SMMU MMIO
// callbacks under the same configuration lease. Keep DMA pinned until reset.
namespace SensorDma {
constexpr size_t tables = 0x4000, bytes = 0x40000;
constexpr uint64_t iova = 0x40000000;
IOBufferMemoryDescriptor *memory;
ArmSmmu4KStreamState routes;
uint32_t irq, fault;

void onFault(void *)
{
    __atomic_store_n(&fault, 1u, __ATOMIC_RELEASE);
    (void)armcpu_spi_mask(irq, true);
    wake(kEvSend);
}

int install()
{
    // K80 live FDT adsprpc-smd compute_cb11 (pd-type 3, SENSORS_STATICPD): 0x1004/0x80, 0x1044/0x20.
    constexpr uint16_t ids[] = {0x1004, 0x1084, 0x1044, 0x1064};
    const sm8650_apps_smmu_io view = {&IpaOwner::regs, IpaOwner::read, nullptr};
    sm8650_apps_smmu_domain domain{};
    bool excluded[128]{};
    for (unsigned i = 0; i < 128; ++i)
        excluded[i] = i < 60 || i > 65 || IpaOwner::faults[i - 60].registered;
    int rc = sm8650_apps_smmu_plan_available(&view, ids, 4, &domain, nullptr, excluded);
    if (rc) return rc;
    const auto &io = IpaOwner::io;
    ArmSmmu4KStream streams[4]{};
    for (unsigned i = 0; i < 4; ++i) streams[i] = {domain.slot[i], ids[i]};
    ArmSmmu4KStreamResult result{};
    rc = ArmSmmu4KCheckFaultedStreams(&io, streams, 4, domain.bank, &result);
    if (rc) return rc;

    const auto flags = IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) |
                       IOOptionBits(kIOMemoryMapperNone);
    memory = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, flags, tables + bytes, tables);
    if (!memory || memory->prepare() != kIOReturnSuccess) return -ENOMEM;
    IOByteCount length = 0;
    const auto pa = memory->getPhysicalSegment(0, &length, kIOMemoryMapperNone);
    auto *va = static_cast<uint8_t *>(memory->getBytesNoCopy());
    if (!pa || !va || length < tables + bytes || (pa & (tables - 1))) return -EINVAL;
    bzero(va, tables + bytes);
    const unsigned code = (domain.id2 >> 4) & 15;
    if (code >= 6) return -ENOTSUP;
    const ArmSmmu4KConfig config = {32, ZornMpss::ipaWidths[code], pa, bytes / 4096};
    const ArmSmmu4KRange range = {iova, pa + tables, bytes, ArmSmmu4KRead | ArmSmmu4KWrite, 1, 3};
    ArmSmmu4KResult built{};
    rc = ArmSmmu4KBuild(&config, &range, 1, reinterpret_cast<uint64_t *>(va), tables / 4096, &built);
    if (rc) return rc;
    cleanToPoc(va, tables + bytes);
    const ArmSmmu4KContextConfig context = {&config, nullptr, &built, nullptr,
        IpaOwner::read(nullptr, 0x20), domain.id2, domain.asid, 1, 0, 1, 0};
    irq = 32 + IpaOwner::contextSpi[domain.bank - 60];
    if (armcpu_spi_attach(irq, false, onFault, nullptr, nullptr, nullptr) != kIOReturnSuccess ||
        armcpu_spi_mask(irq, false) != kIOReturnSuccess) return -EIO;
    ArmSmmu4KProgramResult program{};
    rc = ArmSmmu4KProgramDisabledContext(&io, domain.bank, &context, 1000, &program);
    if (!rc) rc = ArmSmmu4KAttachStreams(&io, &routes, streams, 4, domain.bank, &context, &result);
    if (rc || __atomic_load_n(&fault, __ATOMIC_ACQUIRE)) return rc ? rc : -EIO;
    printf("[ZORN27] fastrpc: SMMU bank=%u streams=4\n", domain.bank);
    zorn_rpc_start(va + tables, (4ULL << 32) | iova);
    return 0;
}

void start()
{
    int rc = -EBUSY;
    if (zorn_apps_config_begin()) {
        const bool borrowed = IpaOwner::regs.va != nullptr;
        rc = borrowed || mapWindow(IpaOwner::regs, SM8650_APPS_SMMU_BASE, IpaOwner::span)
             ? install() : -ENOMEM;
        if (!borrowed) unmap(IpaOwner::regs);
        zorn_apps_config_end();
    }
    if (rc) printf("[ZORN27] fastrpc: DMA setup error=%d\n", rc);
}
} // namespace SensorDma
