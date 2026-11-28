/* SPDX-License-Identifier: GPL-2.0-only */
/* msm_vidc_iris33.c and venus_hfi.c at 38d50357db27. The primary masks
 * the level IRQ. A thread acknowledges the wrapper and services HFI. */
#include <mach/task.h>
#include <kern/clock.h>

extern "C" kern_return_t gic_v3_spi_attach_masked(uint32_t, bool, void (*)(void *, uint32_t), void *);
extern "C" kern_return_t gic_v3_spi_set_enabled_checked(uint32_t, void *, bool);
extern "C" void gic_v3_spi_detach(uint32_t);

namespace {
using IrisIrq26 = IrisClockProbeStorage26::Interrupt;
constexpr uint32_t irisIntid26 = 32 + ZORN_IRIS_GIC_SPI;
constexpr uint32_t irisWrapperMask26 = 0xb0010, irisWrapperStatus26 = 0xb000c;
constexpr uint32_t irisClearA2h26 = 0xa001c, irisA2h26 = 4, irisWatchdog26 = 8;

void irisInterruptPrimary26(void *context, uint32_t intid)
{
    auto &irq = *static_cast<IrisIrq26 *>(context);
    if (intid != irisIntid26) return;
    const auto masked = gic_v3_spi_set_enabled_checked(intid, context, false);
    unsigned waiting = IrisIrq26::Waiting;
    if (!__atomic_compare_exchange_n(&irq.delivery, &waiting,
            masked == KERN_SUCCESS ? IrisIrq26::Posted : IrisIrq26::Failed,
            false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
        __atomic_store_n(&irq.delivery, IrisIrq26::Failed, __ATOMIC_RELEASE);
        return;
    }
    // Preposting covers a level already asserted when the thread unmasks it.
    if (semaphore_signal(irq.event) != KERN_SUCCESS)
        __atomic_store_n(&irq.delivery, IrisIrq26::Failed, __ATOMIC_RELEASE);
}

uint32_t irisIrqRead26(const IrisIrq26 &irq, uint32_t offset)
{
    const auto value = OSReadLittleInt32(irq.registers, offset);
    OSSynchronizeIO();
    return value;
}
void irisIrqWrite26(const IrisIrq26 &irq, uint32_t offset, uint32_t value)
{
    OSWriteLittleInt32(irq.registers, offset, value);
    OSSynchronizeIO();
}
}

IOReturn ZornGen7DarwinBoardOwner::installIrisInterruptLocked26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &s = *storage_;
    auto &probe = s.iris_clock_probe;
    auto &irq = probe.irq;
    if (probe.controllerPhase != Phase::RegistersConfigured || irq.event ||
        !s.iris_resources.providers[3]) return kIOReturnNotReady;
    if (semaphore_create(kernel_task, &irq.event, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS)
        return kIOReturnNoMemory;

    // Resource preparation already verified XNU's controller and three cells.
    auto raw = gic_v3_spi_attach_masked(irisIntid26, false, irisInterruptPrimary26, &irq);
    if (raw != KERN_SUCCESS) {
        // A failed distributor readback follows publication of the slot.
        if (raw != KERN_INVALID_ARGUMENT && raw != KERN_RESOURCE_SHORTAGE && raw != KERN_NAME_EXISTS) {
            probe.controllerPhase = Phase::Uncertain;
        } else {
            semaphore_destroy(kernel_task, irq.event);
            irq.event = nullptr;
        }
        return raw == KERN_NAME_EXISTS ? kIOReturnExclusiveAccess : kIOReturnNotReady;
    }
    if (__atomic_load_n(&irq.delivery, __ATOMIC_ACQUIRE) != IrisIrq26::Idle) {
        probe.controllerPhase = Phase::Uncertain;
        return kIOReturnNotReady;
    }
    irq.registers = reinterpret_cast<volatile void *>(s.iris_resources.vidcMap->getVirtualAddress());
    irq.originalMask = irisIrqRead26(irq, irisWrapperMask26);
    irisIrqWrite26(irq, irisWrapperMask26, irq.originalMask & ~(irisWatchdog26 | irisA2h26));
    probe.controllerPhase = Phase::IrqReady;
    return kIOReturnSuccess;
}

IOReturn ZornGen7DarwinBoardOwner::waitIrisResponseIrq26(uint32_t timeoutMs, uint32_t &status)
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    status = 0;
    if (!timeoutMs) return kIOReturnBadArgument;
    if (!callable()) return kIOReturnNotReady;
    auto &s = *storage_;
    auto &probe = s.iris_clock_probe;
    auto &irq = probe.irq;
    auto *gate = s.gates.startup;
    IORecursiveLockLock(gate);
    auto finish = [&](IOReturn result) { IORecursiveLockUnlock(gate); return result; };
    if (s.stage != Stage::CpuReady ||
        (probe.controllerPhase != Phase::IrqReady && probe.controllerPhase != Phase::IrqServing))
        return finish(kIOReturnNotReady);
    unsigned idle = IrisIrq26::Idle;
    if (!__atomic_compare_exchange_n(&irq.delivery, &idle, IrisIrq26::Waiting, false,
                                      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        probe.controllerPhase = Phase::Uncertain;
        return finish(kIOReturnNotReady);
    }
    probe.controllerPhase = Phase::IrqWaiting;
    uint64_t deadline = 0;
    clock_interval_to_deadline(timeoutMs, NSEC_PER_MSEC, &deadline);
    const auto enabled = gic_v3_spi_set_enabled_checked(irisIntid26, &irq, true);
    IORecursiveLockUnlock(gate);
    const auto wake = enabled == KERN_SUCCESS ? semaphore_wait_deadline(irq.event, deadline) : enabled;
    const bool healthy = callable();
    IORecursiveLockLock(gate);
    // Thread-context disable also drains a running primary before we touch
    // its status or consider the interrupt available for a subsequent wait.
    const auto masked = gic_v3_spi_set_enabled_checked(irisIntid26, &irq, false);
    if (!healthy || s.stage != Stage::CpuReady || probe.controllerPhase != Phase::IrqWaiting ||
        masked != KERN_SUCCESS || wake != KERN_SUCCESS ||
        __atomic_load_n(&irq.delivery, __ATOMIC_ACQUIRE) != IrisIrq26::Posted) {
        probe.controllerPhase = Phase::Uncertain;
        return finish(masked == KERN_SUCCESS && wake == KERN_OPERATION_TIMED_OUT ?
                      kIOReturnTimeout : kIOReturnNotReady);
    }
    status = irisIrqRead26(irq, irisWrapperStatus26);
    irisIrqWrite26(irq, irisClearA2h26, 1); // W1C, also on spurious interrupts.
    if (status & irisWatchdog26) {
        probe.controllerPhase = Phase::Uncertain;
        return finish(kIOReturnError);
    }
    __atomic_store_n(&irq.delivery, IrisIrq26::Idle, __ATOMIC_RELEASE);
    probe.controllerPhase = Phase::IrqServing;
    return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::retireIrisInterruptLocked26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &probe = storage_->iris_clock_probe;
    auto &irq = probe.irq;
    const bool unused = probe.controllerPhase == Phase::IrqReady;
    if (!unused && probe.controllerPhase != Phase::IrqServing) return kIOReturnNotReady;
    if (gic_v3_spi_set_enabled_checked(irisIntid26, &irq, false) != KERN_SUCCESS ||
        __atomic_load_n(&irq.delivery, __ATOMIC_ACQUIRE) != IrisIrq26::Idle) {
        probe.controllerPhase = Phase::Uncertain;
        return kIOReturnNotReady;
    }
    const uint32_t current = irisIrqRead26(irq, irisWrapperMask26);
    constexpr uint32_t bits = irisWatchdog26 | irisA2h26;
    irisIrqWrite26(irq, irisWrapperMask26, (current & ~bits) | (irq.originalMask & bits));
    gic_v3_spi_detach(irisIntid26);
    semaphore_destroy(kernel_task, irq.event);
    irq.event = nullptr;
    irq.registers = nullptr;
    // Retiring a used IRQ gives no evidence that firmware DMA has stopped.
    probe.controllerPhase = unused ? Phase::RegistersConfigured : Phase::IrqRetired;
    return kIOReturnSuccess;
}

IOReturn ZornGen7DarwinBoardOwner::retireIrisResponseIrq26()
{
    if (!callable()) return kIOReturnNotReady;
    auto *gate = storage_->gates.startup;
    IORecursiveLockLock(gate);
    const auto result = retireIrisInterruptLocked26();
    IORecursiveLockUnlock(gate);
    return result;
}
