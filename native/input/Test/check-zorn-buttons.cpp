// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host sanitizer test for ZornButtonsCore26.h (SPMI v7, PON/GPIO APIDs, PDC, tap/storm guards).
#include "../ZornButtonsCore26.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t fakeCore[ZBTN_CORE_SIZE / 4];
static uint32_t fakeCnfg[ZBTN_CNFG_SIZE / 4];
static uint32_t fakeObs[16 * BR_OBS_APID_STRIDE / 4];
static uint32_t fakeChn[16 * BR_CHNL_APID_STRIDE / 4];
static uint32_t fakeIntr[ZBTN_INTR_SIZE / 4];
static uint32_t fakePdc[ZBTN_PDC_SIZE / 4];

static void setReadResult(int apid, uint8_t value) {
    volatile uint32_t *obs = fakeObs + (BR_OBS_APID_STRIDE * (uint32_t)apid) / 4;
    obs[BR_STATUS / 4] = BR_STATUS_DONE;
    obs[BR_RDATA0 / 4] = value;
}

static void markWriteDone(int apid) {
    volatile uint32_t *chn = fakeChn + (BR_CHNL_APID_STRIDE * (uint32_t)apid) / 4;
    chn[BR_STATUS / 4] = BR_STATUS_DONE;
}

int main() {
    memset(fakeCore, 0, sizeof(fakeCore));
    memset(fakeCnfg, 0, sizeof(fakeCnfg));
    memset(fakeObs, 0, sizeof(fakeObs));
    memset(fakeChn, 0, sizeof(fakeChn));
    memset(fakeIntr, 0, sizeof(fakeIntr));
    memset(fakePdc, 0, sizeof(fakePdc));

    fakeCore[0] = BR_VERSION_V7_MIN;
    fakeCore[BR_FEATURES / 4] = 8u;
    fakeCore[(BR_APID_MAP + 4 * 2) / 4] = (1u << 24) | (ZBTN_PON_PPID << 8);
    fakeCore[(BR_APID_MAP + 4 * 5) / 4] = (1u << 24) | (ZBTN_GPIO_PPID << 8);
    fakeCnfg[(BR_CNFG_OWNER + 4 * 2) / 4] = 0;
    fakeCnfg[(BR_CNFG_OWNER + 4 * 5) / 4] = 0;

    zorn_buttons_hw hw{};
    hw.arb.core = fakeCore;
    hw.arb.cnfg = fakeCnfg;
    hw.arb.ee = 0;
    hw.obs = fakeObs;
    hw.chn = fakeChn;
    hw.intr = fakeIntr;
    hw.pdc = fakePdc;
    hw.apids = 8u;
    hw.pon_apid = zorn_buttons_find_apid(&hw, ZBTN_PON_PPID);
    hw.gpio_apid = zorn_buttons_find_apid(&hw, ZBTN_GPIO_PPID);
    assert(hw.pon_apid == 2 && hw.gpio_apid == 5);

    setReadResult(2, 0);
    markWriteDone(2);
    assert(zorn_buttons_arm_peripheral(&hw, 2, ZBTN_POWER_BIT | ZBTN_RESIN_BIT) == 0);
    assert(*zorn_buttons_apid_reg(&hw, 2, ZBTN_ACC_ENABLE) == 1u);

    setReadResult(5, 0);
    markWriteDone(5);
    assert(zorn_buttons_arm_peripheral(&hw, 5, ZBTN_GPIO_BIT) == 0);

    fakePdc[ZBTN_PDC_VERSION / 4] = 0x30200u;
    zorn_buttons_enable_pdc(&hw);
    assert(fakePdc[(ZBTN_PDC_CFG + 4 * ZBTN_PDC_PIN) / 4] == ((1u << 3) | 4u));

    // Active-high PON power + resin, active-low GPIO6 volume up.
    setReadResult(2, ZBTN_POWER_BIT | ZBTN_RESIN_BIT);
    setReadResult(5, 0u);
    assert(zorn_buttons_read_pressed(&hw) == (ZBTN_REPORT_POWER | ZBTN_REPORT_VOL_DOWN | ZBTN_REPORT_VOL_UP));

    setReadResult(2, 0u);
    setReadResult(5, ZBTN_GPIO_BIT);
    assert(zorn_buttons_read_pressed(&hw) == 0u);

    // IRQ ack for PON power + unrelated APID 1 cleanup.
    fakeIntr[0] = (1u << 1) | (1u << 2);
    *zorn_buttons_apid_reg(&hw, 2, ZBTN_IRQ_STATUS) = ZBTN_POWER_BIT;
    uint32_t other = 0;
    int storm = 0;
    uint32_t fired = zorn_buttons_ack_irq(&hw, &other, &storm);
    assert(fired == ZBTN_REPORT_POWER && other == 1u && storm == 0);
    assert(*zorn_buttons_apid_reg(&hw, 1, ZBTN_IRQ_CLEAR) == 0xffu);

    // Spurious storm mask after 1000 empty IRQs.
    fakeIntr[0] = 0;
    for (int i = 0; i < 1000; ++i)
        assert(zorn_buttons_ack_irq(&hw, &other, &storm) == 0u);
    assert(storm == 1 && fakePdc[(ZBTN_PDC_CFG + 4 * ZBTN_PDC_PIN) / 4] == 4u);
    assert(ZBTN_DEFAULT_GAIN_PCT < 10u);

    printf("PASS ZornButtonsCore26: APIDs, arm, active-low/high read, IRQ ack, storm guard, gain=%u%%<10%%\n",
           ZBTN_DEFAULT_GAIN_PCT);
    return 0;
}
