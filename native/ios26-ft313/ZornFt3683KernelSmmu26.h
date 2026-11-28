// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ArmSmmu4KMmio.h"
#include "ZornFt3683AppsSmmuLease.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>

extern "C" kern_return_t gic_v3_spi_attach_masked(uint32_t, bool, void (*)(void *, uint32_t), void *);
extern "C" kern_return_t gic_v3_spi_set_enabled_checked(uint32_t, void *, bool);
extern "C" void gic_v3_spi_detach(uint32_t);

namespace ZornFt3683KernelSmmu26 {

namespace Smmu = ZornFt3683AppsSmmu;
namespace Dma = ZornFt3683DmaMemory;

// Stable lifetime, normally the kernel APPs SMMU owner. Its configuration
// lock serializes attach and detach; interrupt state is separately atomic.
// The actual board owner proves GPII 0/SE4 quiescent before supplying the map.
class Owner {
    OSSharedPtr<IOMemoryMap> aperture_;
    OSSharedPtr<IOBufferMemoryDescriptor> pages_[3];
    Dma::Page tablePages_[2]{};
    Dma::Mapping mapping_{};
    Smmu::Lease lease_;
    ArmSmmu4KMmio mmio_{};
    ArmSmmu4KIo raw_{};
    ArmSmmu4KIo guarded_{};
    uint32_t intids_[3]{};
    uint32_t faultOffsets_[3]{};
    uint32_t fault_ = 0;
    bool live_ = false;
    bool retained_ = false;

    static void interrupt(void *cookie, uint32_t intid)
    {
        auto &owner = *static_cast<Owner *>(cookie);
        for (unsigned i = 0; i < 3; ++i) {
            if (owner.intids_[i] != intid) continue;
            uint32_t value = 0;
            const auto &io = owner.raw_;
            const uint32_t mask = i ? 0xc00001fe : UINT32_MAX;
            if (io.read32(io.cookie, owner.faultOffsets_[i], &value) || (value & mask)) {
                uint32_t none = 0;
                __atomic_compare_exchange_n(&owner.fault_, &none, i + 1, false,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
                gic_v3_spi_set_enabled_checked(intid, &owner, false);
            }
            return;
        }
    }

    bool bind()
    {
        if (ArmSmmu4KBindMmio(&mmio_, &raw_) != ArmSmmu4KSuccess) return false;
        guarded_ = {this, raw_.register_bytes,
            [](void *cookie, size_t at, uint32_t *value) {
                const auto &owner = *static_cast<Owner *>(cookie);
                return owner.raw_.read32(owner.raw_.cookie, at, value);
            },
            [](void *cookie, size_t at, uint64_t *value) {
                const auto &owner = *static_cast<Owner *>(cookie);
                return owner.raw_.read64(owner.raw_.cookie, at, value);
            },
            [](void *cookie, size_t at, uint32_t value) {
                const auto &owner = *static_cast<Owner *>(cookie);
                return owner.fault() ? -1 : owner.raw_.write32(owner.raw_.cookie, at, value);
            },
            [](void *cookie, size_t at, uint64_t value) {
                const auto &owner = *static_cast<Owner *>(cookie);
                return owner.fault() ? -1 : owner.raw_.write64(owner.raw_.cookie, at, value);
            },
            [](void *cookie) {
                const auto &owner = *static_cast<Owner *>(cookie);
                return owner.fault() ? -1 : owner.raw_.barrier(owner.raw_.cookie);
            }};
        return true;
    }

    bool allocate(unsigned index, Dma::Page &page)
    {
        pages_[index] = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) |
            IOOptionBits(kIOMemoryMapperNone), Dma::CpuPageBytes, Dma::CpuPageBytes);
        if (!pages_[index]) return false;
        IOByteCount count = 0;
        page = {static_cast<uint8_t *>(pages_[index]->getBytesNoCopy()),
                pages_[index]->getPhysicalSegment(0, &count, kIOMemoryMapperNone)};
        if (count < Dma::CpuPageBytes || !Dma::valid(page)) return false;
        bzero(page.cpu, Dma::CpuPageBytes);
        return true;
    }

    ArmSmmu4KStatus refuse(ArmSmmu4KStatus result)
    {
        aperture_.reset();
        for (auto &page : pages_) page.reset();
        mapping_ = {};
        return result;
    }

public:
    uint32_t fault() const { return __atomic_load_n(&fault_, __ATOMIC_ACQUIRE); }
    bool retainsHardware() const { return retained_; }
    const Smmu::Plan &plan() const { return lease_.plan(); }
    const Dma::Mapping *mapping() const { return live_ && !fault() ? &mapping_ : nullptr; }

    ArmSmmu4KStatus attachQuiesced(OSSharedPtr<IOMemoryMap> aperture, unsigned ufsBank,
                                  void (*publish)(const void *, size_t))
    {
        if (retained_ || live_) return ArmSmmu4KBusy;
        IOPhysicalLength contiguous = 0;
        if (!aperture || !publish || aperture->getLength() != Smmu::ApertureBytes ||
            aperture->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone) != 0x15000000 ||
            contiguous < Smmu::ApertureBytes || !aperture->getVirtualAddress())
            return ArmSmmu4KArgument;
        aperture_ = aperture;
        mmio_ = {reinterpret_cast<volatile unsigned char *>(aperture_->getVirtualAddress()), Smmu::ApertureBytes};
        if (!bind()) return refuse(ArmSmmu4KArgument);
        auto status = lease_.prepare(guarded_, ufsBank);
        if (status != ArmSmmu4KSuccess) return refuse(status);
        constexpr unsigned widths[] = {32, 36, 40, 42, 44, 48};
        const auto code = (plan().id2 >> 4) & 15;
        if (code >= sizeof(widths) / sizeof(widths[0])) return refuse(ArmSmmu4KUnsupported);
        Dma::Page data{};
        if (!allocate(0, data) || !allocate(1, tablePages_[0]) || !allocate(2, tablePages_[1]))
            return refuse(ArmSmmu4KCapacity);
        status = Dma::build(data, tablePages_[0], tablePages_[1], widths[code], mapping_);
        if (status != ArmSmmu4KSuccess) return refuse(status);
        for (const auto &page : tablePages_) publish(page.cpu, Dma::CpuPageBytes);
        publish(data.cpu, Dma::CpuPageBytes);

        intids_[0] = Smmu::GlobalFaultSpi + 32;
        faultOffsets_[0] = 0x48;
        for (unsigned i = 0; i < 2; ++i) {
            const unsigned bank = plan().domains[i].bank;
            intids_[i + 1] = Smmu::ContextFaultSpis[bank] + 32;
            faultOffsets_[i + 1] = uint32_t(plan().contextBase + bank * Smmu::PageBytes + 0x58);
        }
        // One attach failure can already have published a masked callback.
        // Retain the stable IRQ cookie, mapping and pages starting here.
        retained_ = true;
        for (auto intid : intids_) {
            if (gic_v3_spi_attach_masked(intid, false, interrupt, this) != KERN_SUCCESS)
                return ArmSmmu4KIoError;
        }
        for (auto intid : intids_) {
            if (fault() || gic_v3_spi_set_enabled_checked(intid, this, true) != KERN_SUCCESS)
                return ArmSmmu4KIoError;
        }
        if (fault()) return ArmSmmu4KFault;
        status = lease_.attachQuiesced(guarded_, mapping_, tablePages_, 4096);
        if (status != ArmSmmu4KSuccess || fault())
            return fault() ? ArmSmmu4KFault : status;
        live_ = true;
        return ArmSmmu4KSuccess;
    }

    ArmSmmu4KStatus detachStopped()
    {
        if (!live_ || fault()) return ArmSmmu4KBusy;
        live_ = false;
        auto status = lease_.detachStopped(guarded_, 4096);
        if (status != ArmSmmu4KSuccess || fault())
            return fault() ? ArmSmmu4KFault : status;
        for (auto intid : intids_) {
            if (gic_v3_spi_set_enabled_checked(intid, this, false) != KERN_SUCCESS)
                return ArmSmmu4KIoError;
        }
        if (fault()) return ArmSmmu4KFault;
        for (auto intid : intids_) gic_v3_spi_detach(intid);
        retained_ = false;
        return refuse(ArmSmmu4KSuccess);
    }
};

} // namespace ZornFt3683KernelSmmu26
