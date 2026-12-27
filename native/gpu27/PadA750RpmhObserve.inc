// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "QcomRpmh.h"

static char padA750RpmhReport[280];
static unsigned padA750RpmhReady;
static char padA750CxReport[300];
static unsigned padA750CxReady;
static constexpr unsigned kPadA750RscTcs = 0xd00;
static constexpr uint32_t kPadA750CxProxyLevel = 0x180;

struct PadA750CxActivation {
    uint32_t control, enabled, priorIrq, doneIrq, commandStatus, mxCommandStatus, cx, hardware;
};

static int padActivateA750Cx(const uint32_t *addresses, const uint32_t *levels, unsigned count, uintptr_t tcsBase,
    const QcomRscLayout &layout, PadA750CxActivation &state)
{
    constexpr uint32_t kSlot = 1;
    constexpr unsigned kCommandStatus = 0x40;
    constexpr uint32_t kResponseComplete = (1u << 16) | (1u << 8);
    constexpr uint32_t kSwCollapse = 1u;
    constexpr uint32_t kPowerOn = 1u << 31;

    auto cc = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes, true);
    if (!cc || __atomic_load_n(&padA750Clocks.status, __ATOMIC_ACQUIRE) != 3)
        return -2;

    const uintptr_t ccBase = cc->getVirtualAddress();
    state.cx = read32(ccBase, kPadA750CxControl);
    state.hardware = read32(ccBase, kPadA750CxHardware);
    if (state.cx == UINT32_MAX || state.hardware == UINT32_MAX)
        return -2;

    state.priorIrq = read32(tcsBase, layout.irq_status);
    state.control = read32(tcsBase, layout.control);
    state.enabled = read32(tcsBase, layout.cmd_enable);
    const uint32_t waitMask = read32(tcsBase, layout.wait_for_cmpl);
    // Slot 0 belongs to the GPU. The other active TCSs on this DRV can
    // independently service the radio and other board resources.
    if (!(read32(tcsBase, 0) & kSlot) || (state.priorIrq & kSlot) ||
        state.control || state.enabled || waitMask == UINT32_MAX || read32(tcsBase, layout.status) != 1)
        return -3;

    QcomRpmhWrite writes[12];
    const unsigned request = qcom_rpmh_active_request(&layout, 0, addresses, levels, count,
        writes, sizeof(writes) / sizeof(writes[0]));
    if (!request)
        return -4;
    for (unsigned i = 0; i < request; ++i) {
        write32(tcsBase, writes[i].offset, writes[i].value);
        if (writes[i].offset == layout.control && i + 1 < request &&
            read32(tcsBase, layout.control) != writes[i].value)
            return -4;
    }
    for (unsigned elapsed = 0; elapsed < 20000; elapsed += 10) {
        state.doneIrq = read32(tcsBase, layout.irq_status);
        if (state.doneIrq & kSlot)
            break;
        IODelay(10);
    }
    state.commandStatus = read32(tcsBase, kCommandStatus);
    if (count == 2)
        state.mxCommandStatus = read32(tcsBase, kCommandStatus + layout.cmd_stride);
    if (state.doneIrq == UINT32_MAX || !(state.doneIrq & kSlot) ||
        read32(tcsBase, layout.status) != 1)
        return -5;

    // Clear the trigger before changing AMC mode. These writes only touch our slot.
    constexpr uint32_t kAmcMode = 1u << 16;
    write32(tcsBase, layout.control, kAmcMode);
    if (read32(tcsBase, layout.control) != kAmcMode)
        return -4;
    const unsigned finish = qcom_rpmh_finish(&layout, 0, writes, sizeof(writes) / sizeof(writes[0]));
    for (unsigned i = 0; i < finish; ++i)
        write32(tcsBase, writes[i].offset, writes[i].value);
    write32(tcsBase, layout.wait_for_cmpl, waitMask);
    if (state.commandStatus == UINT32_MAX || (state.commandStatus & kResponseComplete) != kResponseComplete)
        return -6;
    if (count == 2 && (state.mxCommandStatus == UINT32_MAX ||
        (state.mxCommandStatus & kResponseComplete) != kResponseComplete))
        return -6;

    write32(ccBase, kPadA750CxControl, state.cx & ~kSwCollapse);
    state.cx = read32(ccBase, kPadA750CxControl);
    for (unsigned elapsed = 0; elapsed < 2000; ++elapsed) {
        IODelay(1);
        state.hardware = read32(ccBase, kPadA750CxHardware);
        if (state.hardware != UINT32_MAX && (state.hardware & kPowerOn))
            return !(state.cx & kSwCollapse) ? 1 : -7;
    }
    return -7;
}

static void padReadA750Rpmh(bool activateCx, bool observeSmmu, bool startGmuClocks)
{
    // The stock GMU CX regulator uses cx.lvl via APPs RSC DRV 2. Both
    // addresses, the DB extent and the TCS offset come from the board FDT.
    constexpr size_t kCommandDbBytes = 0x20000;
    const auto db = padMapA750Mmio(0x81c60000, kCommandDbBytes);
    QcomRpmhResource cx{}, mx{};
    int dbStatus = QcomRpmhNoDb;
    int mxStatus = QcomRpmhNoDb;
    uint32_t dbVersion = 0;
    auto *copy = db ? static_cast<uint8_t *>(IOMallocData(kCommandDbBytes)) : nullptr;
    if (copy) {
        for (size_t offset = 0; offset < kCommandDbBytes; offset += sizeof(uint32_t)) {
            const uint32_t value = read32(db->getVirtualAddress(), static_cast<unsigned>(offset));
            memcpy(copy + offset, &value, sizeof(value));
        }
        dbStatus = qcom_cmd_db_find(copy, kCommandDbBytes, "cx.lvl", &cx);
        if (!dbStatus)
            memcpy(&dbVersion, copy, sizeof(dbVersion));
        if (startGmuClocks)
            mxStatus = qcom_cmd_db_find(copy, kCommandDbBytes, "mx.lvl", &mx);
        IOFreeData(copy, kCommandDbBytes);
    }

    uint32_t proxyIndex = 0;
    const int proxyStatus = dbStatus ? dbStatus : qcom_rpmh_level_index(&cx, kPadA750CxProxyLevel, &proxyIndex);
    uint32_t drvId = 0, config = 0, interrupts = 0, tcs[3]{};
    const auto rsc = padMapA750Mmio(0x17a20000, 0x10000, activateCx);
    if (rsc) {
        const uintptr_t rscBase = rsc->getVirtualAddress();
        drvId = read32(rscBase, 0);
        config = read32(rscBase, 0x0c);
        const unsigned major = (drvId >> 16) & 0xff;
        // APPs DRV 2 has a single channel and three active TCS slots.
        if (major == 2 || major == 3) {
            const QcomRscLayout layout = qcom_rsc_layout(drvId);
            interrupts = read32(rscBase, kPadA750RscTcs);
            for (unsigned i = 0; i < sizeof(tcs) / sizeof(tcs[0]); ++i)
                tcs[i] = read32(rscBase, kPadA750RscTcs + i * layout.tcs_stride + layout.status);
        }
    }

    snprintf(padA750RpmhReport, sizeof(padA750RpmhReport),
        "OPD2404 A750 RPMh: db=%d db_version=%08x cx_addr=%08x levels=%u proxy=%d proxy_index=%u proxy_level=%04x "
        "drv=%08x cfg=%08x irq_enable=%08x active=%08x,%08x,%08x\n",
        dbStatus, dbVersion, cx.address, cx.level_count, proxyStatus, proxyIndex,
        proxyStatus ? 0u : static_cast<unsigned>(cx.levels[proxyIndex]),
        drvId, config, interrupts, tcs[0], tcs[1], tcs[2]);
    __atomic_store_n(&padA750RpmhReady, 1, __ATOMIC_RELEASE);

    if (activateCx) {
        PadA750CxActivation state{};
        int result = -1;
        uint32_t mxIndex = 0;
        const bool mxValid = !mxStatus && !qcom_rpmh_level_index(&mx, kPadA750CxProxyLevel, &mxIndex) &&
            mx.address != cx.address && (mx.address >> 16) == (cx.address >> 16) &&
            mx.levels[mxIndex] == kPadA750CxProxyLevel;
        if (rsc && drvId == 0x00030200 && config == 0x800c8104 &&
            !proxyStatus && cx.address == 0x00030000 && cx.levels[proxyIndex] == kPadA750CxProxyLevel) {
            const uint32_t addresses[] = {cx.address, mx.address};
            const uint32_t levels[] = {proxyIndex, mxIndex};
            result = padActivateA750Cx(addresses, levels, startGmuClocks && mxValid ? 2 : 1,
                rsc->getVirtualAddress() + kPadA750RscTcs, qcom_rsc_layout(drvId), state);
        }
        snprintf(padA750CxReport, sizeof(padA750CxReport),
            "OPD2404 A750 CX: result=%d control=%08x enabled=%08x irq_before=%08x irq_done=%08x "
            "command=%08x cx=%08x cx_hw=%08x mx_addr=%08x mx_index=%u mx_command=%08x\n",
            result, state.control, state.enabled, state.priorIrq, state.doneIrq, state.commandStatus,
            state.cx, state.hardware, mx.address, mxIndex, state.mxCommandStatus);
        __atomic_store_n(&padA750CxReady, 1, __ATOMIC_RELEASE);
        const int smmuResult = observeSmmu ? padObserveA750Smmu(result) : 0;
        [[maybe_unused]] const int clocks = startGmuClocks ? padStartA750GmuClocks(mxValid ? result : -1, smmuResult) : 0;
#if defined(XNU_PAD_A750_GMU_DMA)
        unsigned dma = 0;
        if (PE_parse_boot_argn("gpu-power", &dma, sizeof(dma)) && dma >= 9)
            padProgramA750GmuDma(smmuResult);
#endif
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
        unsigned firmware = 0;
        if (PE_parse_boot_argn("gpu-power", &firmware, sizeof(firmware)) && firmware >= 9)
            padStartA750GmuFirmware(clocks);
#endif
    }
}

static void padObserveA750Clocks(void *, wait_result_t)
{
    padReadA750Clocks();
    unsigned activate = 0;
    unsigned smmu = 0;
    unsigned gmu = 0;
    const bool activateCx = PE_parse_boot_argn("opd2404-a750-cx-activate", &activate, sizeof(activate))
        && activate == 1;
    const bool observeSmmu = PE_parse_boot_argn("opd2404-a750-smmu-observe", &smmu, sizeof(smmu))
        && smmu == 1;
    const bool startGmuClocks = PE_parse_boot_argn("opd2404-a750-gmu-clocks", &gmu, sizeof(gmu)) && gmu == 1;
    padReadA750Rpmh(activateCx, observeSmmu, startGmuClocks);
    thread_terminate(current_thread());
}
