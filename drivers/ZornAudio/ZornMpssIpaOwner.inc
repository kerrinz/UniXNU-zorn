// SPDX-License-Identifier: BSD-2-Clause-Patent
// The ADSP worker owns configuration. Interrupts use only static storage.
// No GSI or UC command may be issued until both streams are attached.
#ifdef ZORN_MPSS_IPA_TABLES
namespace IpaOwner {
using namespace ZornMpss;
constexpr size_t span = 0x100000;
Window regs;
IOBufferMemoryDescriptor *pool;
IpaDomains domains;
IpaRoutes routes;

struct Fault {
    uint32_t intid;
    uint32_t fired;
    bool registered, enabled;
};
// msm-arm-smmu-pineapple.dtsi CB60..65. CB67 failed GIC readback
// on r445. A free context is usable only with a verified fault SPI.
constexpr uint32_t contextSpi[] = {341,342,343,344,345,395};
Fault faults[6];

#if UNIXNU_IOS26
void interrupt(void *cookie,uint32_t id) {
    auto &f = *static_cast<Fault *>(cookie);
    __atomic_store_n(&f.fired,1u,__ATOMIC_RELEASE);
    (void)gic_v3_spi_set_enabled_checked(id,cookie,false);
    wake(kEvModemState);
}
#else
void interrupt27(void *cookie) {
    auto &f = *static_cast<Fault *>(cookie);
    __atomic_store_n(&f.fired,1u,__ATOMIC_RELEASE);
    (void)armcpu_spi_mask(f.intid,true);
    wake(kEvModemState);
}
#endif
bool faulted() {
    for (auto &f : faults)
        if (__atomic_load_n(&f.fired,__ATOMIC_ACQUIRE)) return true;
    return false;
}
uint32_t read(void *,uint32_t at) {
    return at >= span || (at&3) ? UINT32_MAX : rd(regs,at);
}
const ArmSmmu4KIo io = {
    &regs,span,
    [](void *,size_t at,uint32_t *out) {
        if ((at&3) || at >= span) return -1;
        *out = rd(regs,at);
        return 0;
    },
    [](void *,size_t at,uint64_t *out) {
        if ((at&7) || at >= span) return -1;
        *out = *reinterpret_cast<volatile uint64_t *>(regs.va+at);
        return 0;
    },
    [](void *,size_t at,uint32_t value) {
        if ((at&3) || at >= span) return -1;
        wr(regs,at,value);
        return 0;
    },
    [](void *,size_t at,uint64_t value) {
        if ((at&7) || at >= span) return -1;
        *reinterpret_cast<volatile uint64_t *>(regs.va+at) = value;
        return 0;
    },
    [](void *) { __asm__ volatile("dsb sy" ::: "memory"); return 0; }
};

// Read only our attached context banks after a masked fault. Report the
// IOVA page and syndrome, never the faulting buffer or CPU physical address.
void reportFault() {
    if (routes.phase!=IpaRoutes::Attached || !regs.va) return;
    for (auto bank : routes.banks) {
        if (bank<60 || bank>65 ||
            !__atomic_load_n(&faults[bank-60].fired,__ATOMIC_ACQUIRE)) continue;
        // ID1 0x60000047: 128 pages of 4 KiB before the context banks.
        const auto cb=(128u+bank)*4096u;
        mpssLog("K80 MPSS IPA SMMU bank=%u fsr=%x iovaPage=%x syn=%x\n",
                bank,rd(regs,cb+0x58),rd(regs,cb+0x60)>>12,rd(regs,cb+0x68));
    }
}

int install(IpaIdentity smem) {
    if (!mapWindow(regs,SM8650_APPS_SMMU_BASE,span)) return -ENOMEM;
    sm8650_apps_smmu_domain ap = {}, uc = {};
    const sm8650_apps_smmu_io view = {&regs,read,nullptr};
    constexpr uint16_t streams[] = {0x4a0,0x4a2};
    if (rd(regs,0x20) != 0x4c017e6b || rd(regs,0x24) != 0x60000047 ||
        rd(regs,0x28) != 0x5111) return -ENOTSUP;
    bool excluded[128] = {};
    for (unsigned i = 0; i < 128; ++i) excluded[i] = i < 60 || i > 65;
    int rc;
    for (;;) {
        rc = sm8650_apps_smmu_plan_available(&view,streams,2,&ap,&uc,excluded);
        if (rc) return rc;
        const unsigned selected[] = {ap.bank,uc.bank};
        bool retry = false;
        for (auto bank : selected) {
            auto &f = faults[bank-60];
            if (f.registered) continue;
            f.intid = 32+contextSpi[bank-60];
#if UNIXNU_IOS26
            ZornGicSpiObservation26 obs = {};
            // Match Iris and GMU affinity on this board. Restore the
            // worker's original binding after the distributor readback.
            auto boot = cpu_to_processor(ml_get_boot_cpu_number());
            if (!boot) return -ENODEV;
            auto prior = thread_bind(boot);
            thread_block(THREAD_CONTINUE_NULL);
            const auto kr = gic_v3_spi_attach_masked_observed(f.intid,false,interrupt,&f,&obs);
            thread_bind(prior);
            if (kr != KERN_SUCCESS) {
                mpssLog("K80 MPSS ipa irq=%u kr=%d mask=%x group=%u mod=%u route=%u\n",
                        f.intid,int(kr),obs.readMask,obs.group,obs.modifier,
                        unsigned(obs.route == obs.requestedRoute));
                excluded[bank] = true;
                retry = true;
                break;
            }
#else
            const IOReturn kr = armcpu_spi_attach(f.intid,false,interrupt27,&f,nullptr,nullptr);
            if (kr != kIOReturnSuccess) {
                mpssLog("K80 MPSS ipa irq=%u kr=%d\n",f.intid,int(kr));
                excluded[bank] = true;
                retry = true;
                break;
            }
            (void)armcpu_spi_mask(f.intid,true);
#endif
            f.registered = true;
        }
        if (!retry) break;
    }
    mpssLog("K80 MPSS ipa banks=%u/%u slots=%u/%u\n",ap.bank,uc.bank,
            unsigned(ap.slot[0]),unsigned(uc.slot[0]));
    const auto flags = (IOOptionBits)kIODirectionInOut | (IOOptionBits)kIOMemoryPhysicallyContiguous;
    auto *memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,flags,ipaPoolBytes,0xfffffffffffff000ULL);
    if (!memory) return -ENOMEM;
    if (memory->prepare() != kIOReturnSuccess) {
        memory->release();
        return -ENOMEM;
    }
    pool = memory;
    IOByteCount bytes = 0;
    const auto pa = pool->getPhysicalSegment(0,&bytes,kIOMemoryMapperNone);
    auto *va = static_cast<uint64_t *>(pool->getBytesNoCopy());
    if (!va || bytes < ipaPoolBytes) return -ENOMEM;
    bzero(va,ipaPoolBytes);

    rc = domains.prepare(smem,rd(regs,0x20),ap.id2,ap.asid,uc.asid,pa,va,ipaPoolBytes);
    if (rc) return rc;
    cleanToPoc(va,ipaPoolBytes);
    for (auto &f : faults) {
        if (!f.registered) continue;
        f.enabled = true;
#if UNIXNU_IOS26
        if (gic_v3_spi_set_enabled_checked(f.intid,&f,true) != KERN_SUCCESS) return -EIO;
#else
        if (armcpu_spi_mask(f.intid,false) != kIOReturnSuccess) return -EIO;
#endif
    }
    if (faulted()) return -EIO;
    // Program both routes while the APPS SMMU configuration lease is held.
    rc = routes.attach(io,domains,ap,uc);
    return faulted() ? -EIO : rc;
}

// Called under the configuration lease, only before PAS 15 or after shutdown.
// Failed programming can leave a walker live. Never release its backing pages.
int discard() {
    if (routes.phase == IpaRoutes::Retain) return -EBUSY;
    if (routes.phase == IpaRoutes::Attached && routes.stop(io)) return -EIO;
    for (auto &f : faults) {
#if UNIXNU_IOS26
        if (f.enabled && gic_v3_spi_set_enabled_checked(f.intid,&f,false) != KERN_SUCCESS) return -EIO;
#else
        if (f.enabled && armcpu_spi_mask(f.intid,true) != kIOReturnSuccess) return -EIO;
#endif
        f.enabled = false;
    }
    if (pool) {
        pool->complete();
        pool->release();
        pool = nullptr;
    }
    unmap(regs);
    return 0;
}
void start(IpaIdentity smem) {
    if (!smem.bytes || !zorn_apps_config_begin()) return;
    int rc = install(smem);
    if (rc) (void)discard();
    zorn_apps_config_end();
    mpssLog("K80 MPSS ipa attach=%d phase=%u fault=%u\n",rc,unsigned(routes.phase),unsigned(faulted()));
}
int stop() {
    if (!regs.va) return 0;
    if (!zorn_apps_config_begin()) return -EBUSY;
    int rc = discard();
    zorn_apps_config_end();
    mpssLog("K80 MPSS ipa detach=%d phase=%u fault=%u\n",rc,unsigned(routes.phase),unsigned(faulted()));
    return rc;
}
}
#endif
