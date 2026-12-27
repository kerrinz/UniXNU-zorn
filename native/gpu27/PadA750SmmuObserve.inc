// SPDX-License-Identifier: BSD-2-Clause-Patent
static char padA750SmmuReport[280];
static unsigned padA750SmmuReady;
static char padA750SmmuClockReport[192];
static unsigned padA750SmmuClockReady;
static char padA750DmaRoutes[560];
static unsigned padA750DmaRoutesReady;
static char padA750DmaBanks[280];
static unsigned padA750DmaBanksReady;
static constexpr uint64_t kPadA750SmmuBase = 0x03da0000;
static constexpr uint64_t kPadA750SmmuBytes = 0x40000;

struct PadA750SmmuObservation {
    uint32_t ahb, hlos, scr0, id0, id1, id2, gfsr;
    uint32_t gpllVote, hubCommand, hubConfig, hubBranch, cxoAon, demet;
};

static void padReadA750Dma(const PadA750SmmuObservation &state)
{
    // The physical SM8650 observation reports legacy SMS, 24 stream
    // match slots, and 22 stage-1 banks in the second half of the aperture.
    if (state.id0 != 0x4c017e18 || state.id1 != 0x40000016 || state.id2 != 0x00005511 || state.gfsr)
        return;
    constexpr unsigned kSlots = 24;
    constexpr unsigned kBanks = 22;
    constexpr unsigned kBankOffset = 0x20000;
    constexpr unsigned kBankStride = 0x1000;
    auto mmio = padMapA750Mmio(kPadA750SmmuBase, kPadA750SmmuBytes);
    if (!mmio)
        return;
    const uintptr_t base = mmio->getVirtualAddress();

    size_t length = snprintf(padA750DmaRoutes, sizeof(padA750DmaRoutes),
        "OPD2404 A750 DMA-routes: slots=%u smr_s2cr=", kSlots);
    for (unsigned slot = 0; slot < kSlots; ++slot) {
        const uint32_t smr = read32(base, 0x800 + 4 * slot);
        const uint32_t s2cr = read32(base, 0xc00 + 4 * slot);
        length += snprintf(padA750DmaRoutes + length, sizeof(padA750DmaRoutes) - length,
            "%08x:%08x%c", smr, s2cr, slot + 1 == kSlots ? '\n' : ',');
    }
    __atomic_store_n(&padA750DmaRoutesReady, 1, __ATOMIC_RELEASE);

    length = snprintf(padA750DmaBanks, sizeof(padA750DmaBanks),
        "OPD2404 A750 DMA-banks: banks=%u sctlr=", kBanks);
    for (unsigned bank = 0; bank < kBanks; ++bank) {
        const uint32_t sctlr = read32(base, kBankOffset + kBankStride * bank);
        length += snprintf(padA750DmaBanks + length, sizeof(padA750DmaBanks) - length,
            "%08x%c", sctlr, bank + 1 == kBanks ? '\n' : ',');
    }
    __atomic_store_n(&padA750DmaBanksReady, 1, __ATOMIC_RELEASE);
}

static int padEnableA750Hub(uintptr_t ccBase, PadA750SmmuObservation &state)
{
    constexpr unsigned kHub = 0x93e8;
    constexpr unsigned kHubRcg = 0x93ec;
    constexpr unsigned kCxoAon = 0x9004;
    constexpr unsigned kDemet = 0x900c;
    constexpr unsigned kGpll0MainEnable = 1u << 15;
    // The exact stock A750 catalog uses 200 MHz: GPLL0 at 600 MHz, /3.
    constexpr unsigned kGpll0Parent = 5;
    constexpr unsigned kDivideByThree = 5;
    auto gcc = padMapA750Mmio(0x00152000, 0x1000, true);
    if (!gcc)
        return -1;

    // The stock GPUCC probe enables these branches before registering HUB.
    state.cxoAon = read32(ccBase, kCxoAon);
    state.demet = read32(ccBase, kDemet);
    if (state.cxoAon == UINT32_MAX || state.demet == UINT32_MAX)
        return -1;
    write32(ccBase, kCxoAon, state.cxoAon | 1u);
    write32(ccBase, kDemet, state.demet | 1u);
    IODelay(10);
    state.cxoAon = read32(ccBase, kCxoAon);
    state.demet = read32(ccBase, kDemet);

    const uintptr_t gccBase = gcc->getVirtualAddress();
    state.gpllVote = read32(gccBase, 0);
    if (state.gpllVote == UINT32_MAX)
        return -1;
    write32(gccBase, 0, state.gpllVote | kGpll0MainEnable);
    IODelay(10);
    state.gpllVote = read32(gccBase, 0);
    if (state.gpllVote == UINT32_MAX || !(state.gpllVote & kGpll0MainEnable))
        return -1;

    PadA750ClockWindows windows{ccBase, 0};
    const gpb_io io = padA750ClockIo(windows);
    gpb_result observation{};
    unsigned polls = 0;
    const int configured = gpb_rcg_set(&io, &observation, kHubRcg, kGpll0Parent,
        kDivideByThree, &state.hubConfig, &polls);
    state.hubCommand = read32(ccBase, kHubRcg);
    state.hubBranch = read32(ccBase, kHub);
    if (configured || state.hubBranch == UINT32_MAX ||
        (state.hubConfig & 0x71f) != ((kGpll0Parent << 8) | kDivideByThree))
        return -2;
    write32(ccBase, kHub, state.hubBranch | 1u);
    for (unsigned elapsed = 0; elapsed < 500; elapsed += 10) {
        IODelay(10);
        state.hubBranch = read32(ccBase, kHub);
        if (!(state.hubBranch & (1u << 31)))
            return 0;
    }
    return -3;
}

static int padObserveA750SmmuRegisters(PadA750SmmuObservation &state)
{
    constexpr unsigned kAhb = 0x911c;
    constexpr unsigned kHlosSmmu = 0x7000;
    constexpr uint32_t kBranchEnable = 1;
    constexpr uint32_t kClockOff = 1u << 31;
    constexpr uint32_t kCxPowerOn = 1u << 31;
    // The stock SMMU also takes GCC MEMNOC-GFX and SNOC-DVM-GFX. The
    // firmware leaves both enabled. MEMNOC has hardware clock gating.
    if (!(padA750Clocks.memnoc & kBranchEnable) || padA750Clocks.memnoc == UINT32_MAX ||
        !(padA750Clocks.dvm & kBranchEnable) || padA750Clocks.dvm == UINT32_MAX)
        return -2;

    auto cc = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes, true);
    if (!cc)
        return -2;
    const uintptr_t ccBase = cc->getVirtualAddress();
    state.ahb = read32(ccBase, kAhb);
    state.hlos = read32(ccBase, kHlosSmmu);
    if (state.ahb == UINT32_MAX || state.hlos == UINT32_MAX)
        return -3;

    write32(ccBase, kAhb, state.ahb | kBranchEnable);
    IODelay(10);
    state.ahb = read32(ccBase, kAhb);
    if ((state.ahb & (kBranchEnable | kClockOff)) != kBranchEnable) {
        const int hub = padEnableA750Hub(ccBase, state);
        if (hub)
            return -7;
        state.ahb = read32(ccBase, kAhb);
        if (state.ahb == UINT32_MAX)
            return -3;
        write32(ccBase, kAhb, state.ahb | kBranchEnable);
        IODelay(10);
        state.ahb = read32(ccBase, kAhb);
    }
    write32(ccBase, kHlosSmmu, state.hlos | kBranchEnable);
    for (unsigned elapsed = 0; elapsed < 500; elapsed += 10) {
        state.hlos = read32(ccBase, kHlosSmmu);
        if (!(state.hlos & kClockOff))
            break;
        IODelay(10);
    }
    const uint32_t cx = read32(ccBase, kPadA750CxHardware);
    if (cx == UINT32_MAX || !(cx & kCxPowerOn) || (state.ahb & kClockOff) ||
        (state.hlos & kClockOff) || !(state.hlos & kBranchEnable))
        return -4;

    // GPUCC reports CLK_OFF separately from the branch vote. Preserve both
    // readings before entering the GPU SMMU aperture.
    snprintf(padA750SmmuClockReport, sizeof(padA750SmmuClockReport),
        "OPD2404 A750 SMMU-clock: ahb=%08x hlos=%08x hub_branch=%08x cxo=%08x demet=%08x\n",
        state.ahb, state.hlos, state.hubBranch, state.cxoAon, state.demet);
    __atomic_store_n(&padA750SmmuClockReady, 1, __ATOMIC_RELEASE);
    IOSleep(1100);

    // The bound board describes its GPU SMMU at 0x03da0000. Only read
    // architectural global registers until this instance's geometry is known.
    auto smmu = padMapA750Mmio(kPadA750SmmuBase, 0x1000);
    if (!smmu)
        return -5;
    const uintptr_t base = smmu->getVirtualAddress();
    state.id0 = read32(base, 0x20);
    if (!state.id0 || state.id0 == UINT32_MAX)
        return -6;
    state.id1 = read32(base, 0x24);
    state.id2 = read32(base, 0x28);
    state.scr0 = read32(base, 0x00);
    state.gfsr = read32(base, 0x48);
    if (!state.id1 || state.id1 == UINT32_MAX || !state.id2 || state.id2 == UINT32_MAX)
        return -6;
    return 1;
}

static int padObserveA750Smmu(int cxResult)
{
    PadA750SmmuObservation state{};
    const int result = cxResult == 1 ? padObserveA750SmmuRegisters(state) : -1;
    snprintf(padA750SmmuReport, sizeof(padA750SmmuReport),
        "OPD2404 A750 SMMU: result=%d ahb=%08x hlos=%08x scr0=%08x id0=%08x id1=%08x id2=%08x gfsr=%08x "
        "gpll_vote=%08x hub_cmd=%08x hub_cfg=%08x hub_branch=%08x cxo=%08x demet=%08x\n",
        result, state.ahb, state.hlos, state.scr0, state.id0, state.id1, state.id2, state.gfsr,
        state.gpllVote, state.hubCommand, state.hubConfig, state.hubBranch, state.cxoAon, state.demet);
    __atomic_store_n(&padA750SmmuReady, 1, __ATOMIC_RELEASE);
    unsigned dma = 0;
    if (result == 1 && PE_parse_boot_argn("opd2404-a750-dma-survey", &dma, sizeof(dma)) && dma == 1)
        padReadA750Dma(state);
    return result;
}
