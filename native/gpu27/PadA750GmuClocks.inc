// SPDX-License-Identifier: BSD-2-Clause-Patent
static char padA750GmuClockReport[300];
static unsigned padA750GmuClockReady;

struct PadA750GmuClocks {
    uint32_t pllMode, pllOpmode, pllL, pllAlpha, rcg, gmu, cxo, axi, memnoc;
};

static int padStartA750GmuClockTree(PadA750GmuClocks &state)
{
    // The bound Gen3 steps select the OEM lowest GMU OPP, 260 MHz.
    // Its PLL1 configuration produces 520 MHz and RCG source 3 divides by two.
    constexpr unsigned kPll1 = 0x1000;
    constexpr unsigned kPllL = 0x1b;
    constexpr unsigned kPllAlpha = 0x1555;
    constexpr unsigned kPllAlphaReg = 0x14;
    constexpr unsigned kGmuRcg = 0x9318;
    constexpr unsigned kGmuParent = 3;
    constexpr unsigned kDivideByTwo = 3;
    auto cc = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes, true);
    auto gcc = padMapA750Mmio(0x00171000, 0x1000, true);
    if (!cc || !gcc)
        return -2;
    PadA750ClockWindows windows{cc->getVirtualAddress(), gcc->getVirtualAddress()};
    const uint32_t cx = read32(windows.cc, kPadA750CxHardware);
    if (cx == UINT32_MAX || !(cx & (1u << 31)))
        return -2;
    const gpb_io io = padA750ClockIo(windows);
    gpb_result observation{};

    state.pllMode = read32(windows.cc, kPll1 + GPB_PLL_MODE);
    state.pllOpmode = read32(windows.cc, kPll1 + GPB_PLL_OPMODE);
    state.pllL = read32(windows.cc, kPll1 + GPB_PLL_L_VAL);
    state.pllAlpha = read32(windows.cc, kPll1 + kPllAlphaReg);
    if (state.pllMode == UINT32_MAX || state.pllOpmode == UINT32_MAX ||
        state.pllL == UINT32_MAX || state.pllAlpha == UINT32_MAX)
        return -3;
    if (!gpb_pll_running(state.pllMode, state.pllOpmode)) {
        if (gpb_pll_configure(&io, &observation, kPll1, kPllL, kPllAlpha))
            return -3;
        write32(windows.cc, kPll1 + GPB_PLL_OPMODE, GPB_PLL_RUN);
        for (unsigned elapsed = 0; elapsed < 1500; ++elapsed) {
            state.pllMode = read32(windows.cc, kPll1 + GPB_PLL_MODE);
            if (state.pllMode != UINT32_MAX && (state.pllMode & GPB_PLL_LOCK_DET))
                break;
            IODelay(1);
        }
        if (state.pllMode == UINT32_MAX || !(state.pllMode & GPB_PLL_LOCK_DET))
            return -4;
        const uint32_t user = read32(windows.cc, kPll1 + GPB_PLL_USER_CTL);
        if (user == UINT32_MAX)
            return -4;
        write32(windows.cc, kPll1 + GPB_PLL_USER_CTL, user | GPB_PLL_OUT_MASK);
        write32(windows.cc, kPll1 + GPB_PLL_MODE, state.pllMode | GPB_PLL_OUTCTRL);
    }
    state.pllMode = read32(windows.cc, kPll1 + GPB_PLL_MODE);
    state.pllOpmode = read32(windows.cc, kPll1 + GPB_PLL_OPMODE);
    state.pllL = read32(windows.cc, kPll1 + GPB_PLL_L_VAL);
    state.pllAlpha = read32(windows.cc, kPll1 + kPllAlphaReg);
    if (state.pllMode == UINT32_MAX || !gpb_pll_running(state.pllMode, state.pllOpmode) ||
        !(state.pllMode & GPB_PLL_LOCK_DET) || (state.pllL & 0xffff) != kPllL || state.pllAlpha != kPllAlpha)
        return -4;

    unsigned polls = 0;
    if (gpb_rcg_set(&io, &observation, kGmuRcg, kGmuParent, kDivideByTwo, &state.rcg, &polls) ||
        (state.rcg & 0x71f) != ((kGmuParent << 8) | kDivideByTwo))
        return -5;

    if (gpb_set_bit0(&io, &observation, GPB_WIN_GPUCC, GPB_CC_CXO_CLK) ||
        gpb_set_bit0(&io, &observation, GPB_WIN_GCC_GPU, GPB_GCC_DDRSS_GPU_AXI) ||
        gpb_set_bit0(&io, &observation, GPB_WIN_GCC_GPU, GPB_GCC_GPU_MEMNOC_GFX) ||
        gpb_set_bit0(&io, &observation, GPB_WIN_GPUCC, GPB_CC_CX_GMU_CLK))
        return -6;
    IODelay(10);
    state.cxo = read32(windows.cc, GPB_CC_CXO_CLK);
    state.axi = read32(windows.gcc, GPB_GCC_DDRSS_GPU_AXI);
    state.memnoc = read32(windows.gcc, GPB_GCC_GPU_MEMNOC_GFX);
    for (unsigned elapsed = 0; elapsed < 500; ++elapsed) {
        state.gmu = read32(windows.cc, GPB_CC_CX_GMU_CLK);
        if (gpb_clock_on(state.gmu) && (state.gmu & GPB_CBCR_ENABLE))
            return 1;
        IODelay(1);
    }
    return -7;
}

static int padStartA750GmuClocks(int cxResult, int smmuResult)
{
    PadA750GmuClocks state{};
    const int result = cxResult == 1 && smmuResult == 1 ? padStartA750GmuClockTree(state) : -1;
    snprintf(padA750GmuClockReport, sizeof(padA750GmuClockReport),
        "OPD2404 A750 GMU-clock: result=%d pll_mode=%08x pll_op=%08x pll_l=%08x pll_alpha=%08x "
        "rcg=%08x gmu=%08x cxo=%08x axi=%08x memnoc=%08x\n", result, state.pllMode, state.pllOpmode,
        state.pllL, state.pllAlpha, state.rcg, state.gmu, state.cxo, state.axi, state.memnoc);
    __atomic_store_n(&padA750GmuClockReady, 1, __ATOMIC_RELEASE);
    return result;
}
