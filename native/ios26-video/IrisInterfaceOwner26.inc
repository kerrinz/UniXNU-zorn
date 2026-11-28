/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn ZornGen7DarwinBoardOwner::prepareIrisInterface26()
{
    using namespace ZornGen7Clock;using I=IrisInterfaceStorage26;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_interface;auto &clocks=s.iris_pll_clocks;
    if(s.stage!=Stage::CpuReady || !s.clocks || !s.owned_native_graph.cpu_graph_complete ||
       !p.provider_bound || p.attempted || !clocks.ready || clocks.retained ||
       !s.iris_supplies.ready || s.iris_supplies.retained || !s.iris_resources.providers[0])return finish(kIOReturnNotReady);
    // qcom_cc_runtime_init obtains no ICC path when the actual node has no
    // interconnect property. Reject an unimplemented path, do not fake a vote.
    auto &device=*s.iris_resources.providers[0];
    OSSharedPtr<OSObject> icc(device.copyProperty("interconnects"),OSNoRetain),
        names(device.copyProperty("interconnect-names"),OSNoRetain);
    if(icc || names || device.pm_vars)return finish(kIOReturnUnsupported);
    p.attempted=true;p.phase=I::Retained;
    if (!s.owned_native_clock_graph || !s.owned_native_clock_graph->graph.gcc.node ||
        !s.clocks->irisInterfaceIsAlwaysOn26(clocks.consumer,*s.owned_native_clock_graph->graph.gcc.node,s.gates.startup))
        return finish(kIOReturnNotReady);
    // gcc_pineapple_probe keeps GCC_VIDEO_AHB_CLK on outside the clock table.
    // Serialize the RMW with branch operations sharing this GCC mapping.
    constexpr size_t offset = 0x32004;
    const auto &gcc = s.owned_gcc;
    const auto address = reinterpret_cast<uintptr_t>(gcc.mapped);
    if (!s.gates.clock_enable || !address || (address & 3u) || gcc.source_word_origin ||
        gcc.bytes < offset + sizeof(uint32_t) || address > UINTPTR_MAX - offset - 3u)
        return finish(kIOReturnNotReady);
    const IOInterruptState irq = IOSimpleLockLockDisableInterrupt(s.gates.clock_enable);
    const uint32_t value = OSReadLittleInt32(gcc.mapped,offset);
    OSSynchronizeIO();
    if (!(value & 1u)) {
        OSWriteLittleInt32(gcc.mapped,offset,value | 1u);
        OSSynchronizeIO();
    }
    const bool enabled = OSReadLittleInt32(gcc.mapped,offset) & 1u;
    OSSynchronizeIO();
    IOSimpleLockUnlockEnableInterrupt(s.gates.clock_enable,irq);
    if (!enabled) return finish(kIOReturnNotReady);
    p.phase=I::Prepared;
    return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::enableIrisInterface26(int32_t &sourceError)
{
    using I=IrisInterfaceStorage26;sourceError=INT32_MIN;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);auto &p=s.iris_interface;
    if(s.stage!=Stage::CpuReady || p.phase!=I::Prepared || s.iris_supplies.retained ||
       s.iris_supplies.rails[0].state!=IrisSupplyStorage26::Prepared ||
       s.iris_supplies.rails[1].state!=IrisSupplyStorage26::Prepared) {
        IORecursiveLockUnlock(s.gates.startup);return kIOReturnNotReady;
    }
    p.phase=I::Transition;IORecursiveLockUnlock(s.gates.startup);
    // MiCode common.c votes both MIN_SVS floors. The NULL iface has no runtime gate transition.
    IOReturn status=enableIrisSupply26(0,sourceError);
    if(status==kIOReturnSuccess)status=enableIrisSupply26(1,sourceError);
    IORecursiveLockLock(s.gates.startup);p.phase=status==kIOReturnSuccess?I::Enabled:I::Retained;
    IORecursiveLockUnlock(s.gates.startup);return status;
}

IOReturn ZornGen7DarwinBoardOwner::disableIrisInterfaceAfterQuiescence26(int32_t &sourceError)
{
    using I=IrisInterfaceStorage26;using namespace ZornGen7Clock;sourceError=INT32_MIN;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);auto &p=s.iris_interface;
    if(s.stage!=Stage::CpuReady || p.phase!=I::Enabled || s.iris_supplies.retained ||
       s.iris_supplies.busy || (s.iris_supplies.rails[2].state != IrisSupplyStorage26::Prepared &&
       s.iris_supplies.rails[2].state != IrisSupplyStorage26::Disabled)) {
        IORecursiveLockUnlock(s.gates.startup);return kIOReturnNotReady;
    }
    p.phase=I::Transition;IORecursiveLockUnlock(s.gates.startup);
    IOReturn status=disableIrisSupplyAfterQuiescence26(0,sourceError);
    if(status==kIOReturnSuccess)status=disableIrisSupplyAfterQuiescence26(1,sourceError);
    IORecursiveLockLock(s.gates.startup);p.phase=status==kIOReturnSuccess?I::Released:I::Retained;
    IORecursiveLockUnlock(s.gates.startup);return status;
}
