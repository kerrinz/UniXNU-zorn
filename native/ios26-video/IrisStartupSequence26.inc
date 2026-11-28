/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisProbeReport26.h"
namespace { IrisProbeReport26 irisProbeReport26; }
extern "C" IrisProbeSnapshot26 zorn26_iris_probe_snapshot()
{
    return irisProbeReport26.snapshot();
}

IOReturn ZornGen7DarwinBoardOwner::probeIrisBeforeFirmware26(IORegistryEntry &root, OSObject &treeOwner,
    const char *&stage, int32_t &sourceError)
{
    stage = "resources";
    sourceError = INT32_MIN;
    irisProbeReport26.enter(stage);
    IOReturn status = prepareIrisResources26(root, treeOwner, &sourceError);
    auto step = [&](const char *name, auto action) {
        if (status != kIOReturnSuccess) return;
        stage = name;
        sourceError = INT32_MIN;
        irisProbeReport26.enter(stage);
        status = action();
    };
    step("supplies", [&] { return prepareIrisSuppliesFromResources26(&sourceError); });
    step("mmcx", [&] { return prepareIrisMmcxRail26(); });
    step("pll-objects", [&] { return prepareIrisPllClocks26(); });
    step("interface", [&] { return prepareIrisInterface26(); });
    step("rcg-objects", [&] { return prepareIrisRcgClocks26(); });
    step("divider-objects", [&] { return prepareIrisDividerClocks26(); });
    step("branch-objects", [&] { return prepareIrisBranchClocks26(); });
    step("clock-parents", [&] { return initializeIrisClockParents26(sourceError); });
    step("rcg-register", [&] {
        int32_t rcgStep = INT32_MIN;
        const IOReturn r = registerIrisRcgClocks26(sourceError, &rcgStep);
        if (r && sourceError == INT32_MIN && rcgStep != INT32_MIN) sourceError = rcgStep;
        return r;
    });
    step("divider-register", [&] { return registerIrisDividerClocks26(sourceError); });
    step("provider-publish", [&] { return registerIrisBranchClocks26(sourceError); });
    // MVS0C owns a separate MXC voter in addition to the two VIDEOCC floors.
    constexpr unsigned mvs0cParent = 2;
    step("mvs0c-parent", [&] { return enableIrisSupply26(mvs0cParent, sourceError); });
    step("hardware-and-irq", [&] { return powerIrisHardware26(sourceError); });

    // This bring-up path never starts firmware or submits DMA. Retire the
    // unused IRQ and balance the successful power epoch in dependency order.
    step("hardware-release", [&] { return unwindIrisHardwareBeforeFirmware26(); });
    step("controller-release", [&] { return unwindIrisControllerBeforeHardware26(); });
    step("mvs0c-parent-release", [&] { return disableIrisSupplyAfterQuiescence26(mvs0cParent, sourceError); });
    step("interface-release", [&] { return disableIrisInterfaceAfterQuiescence26(sourceError); });
    if (!status) stage = "pre-firmware-probe-complete";
    return status;
}
