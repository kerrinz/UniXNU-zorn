// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Include after QcomRpmh.h. Offsets relative to the APPS TCS bank.
// Caller owns TCS2 until return. A timeout quarantines the slot until reboot.
template<class Read, class Write, class Wait>
static int zornPollTcs2(const QcomRscLayout &layout, const uint32_t *addr,
                        const uint32_t *value, unsigned count, Read readReg,
                        Write writeReg, Wait wait)
{
    constexpr unsigned slot = 2, bit = 1u << slot;
    const unsigned base = layout.tcs_stride * slot;
    QcomRpmhWrite ops[20];
    const unsigned n = qcom_rpmh_active_request(&layout, slot, addr, value, count, ops, 20);
    if (!n) return -22;
    if (readReg(base + layout.status) != 1u || readReg(base + layout.cmd_enable)) return -16;
    const uint32_t mask = readReg(0);
    if (mask & bit) writeReg(0, mask & ~bit);
    for (unsigned i = 0; i < n; ++i) writeReg(ops[i].offset, ops[i].value);
    // Same completion protocol as the K80 DDR voter. A masked interrupt
    // need not latch in IRQ_STATUS. Flush the trigger before polling.
    (void)readReg(base + layout.control);
    for (unsigned i = 0; i < 50; ++i) {
        wait();
        if (readReg(base + layout.status) != 1u) continue;
        writeReg(base + layout.control, 1u << 16);
        const unsigned m = qcom_rpmh_finish(&layout, slot, ops, 20);
        for (unsigned j = 0; j < m; ++j) writeReg(ops[j].offset, ops[j].value);
        writeReg(base + layout.wait_for_cmpl, 0);
        if (!m || readReg(base + layout.cmd_enable) || readReg(base + layout.status) != 1u)
            return -60;
        if (mask & bit) writeReg(0, readReg(0) | bit);
        return 0;
    }
    return -60;
}
