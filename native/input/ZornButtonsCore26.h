// SPDX-License-Identifier: BSD-2-Clause-Patent
// Pure register-pointer core for K80 (SM8650) hardware buttons:
// - Power & Volume Down: PMK8550 PON (SPMI SID 0, PPID 0x013, bits 7 & 6)
// - Volume Up: PM8550 GPIO 6 (SPMI SID 1, PPID 0x18d, bit 0, active low)
// - SPMI PMIC Arbiter v7 (core 0xc400000, cnfg 0xc42d000, obsrvr 0xc440000,
//   intr 0xc4c0000, chnls 0xc500000, EE 0) -> PDC pin 1 -> GIC SPI 481 (INTID 513).
#ifndef ZORN_BUTTONS_CORE26_H
#define ZORN_BUTTONS_CORE26_H

#include <stdint.h>
#include "../../../UniXNU-sheng/package/BootResetCore.h"

enum {
    ZBTN_CORE_BASE = 0xc400000u, ZBTN_CORE_SIZE = 0x3000u,
    ZBTN_CNFG_BASE = 0xc42d000u, ZBTN_CNFG_SIZE = 0x4000u,
    ZBTN_OBSRVR_BASE = 0xc440000u,
    ZBTN_INTR_BASE = 0xc4c0000u, ZBTN_INTR_SIZE = 0x1000u,
    ZBTN_CHNLS_BASE = 0xc500000u,
    ZBTN_PDC_BASE = 0xb220000u, ZBTN_PDC_SIZE = 0x2000u,

    ZBTN_PON_PPID = 0x013u,
    ZBTN_GPIO_PPID = 0x18du,
    ZBTN_POWER_BIT = 1u << 7,
    ZBTN_RESIN_BIT = 1u << 6,
    ZBTN_GPIO_BIT = 1u << 0,

    ZBTN_ACC_ENABLE = 0x100u,
    ZBTN_IRQ_STATUS = 0x104u,
    ZBTN_IRQ_CLEAR = 0x108u,

    ZBTN_RT_STS = 0x10u,
    ZBTN_SET_TYPE = 0x11u,
    ZBTN_POL_HIGH = 0x12u,
    ZBTN_POL_LOW = 0x13u,
    ZBTN_LATCHED_CLR = 0x14u,
    ZBTN_EN_SET = 0x15u,

    ZBTN_PDC_PIN = 1u,
    ZBTN_PDC_SPI = 481u,
    ZBTN_GIC_INTID = 32u + ZBTN_PDC_SPI,
    ZBTN_PDC_VERSION = 0x1000u,
    ZBTN_PDC_CFG = 0x110u,
    ZBTN_PDC_ENABLE_BANK = 0x10u,

    // HID Report 2 Consumer bits (matches UniXNU NativeHidInput):
    // bit 0: Menu, bit 1: Power, bit 2: Volume Increment, bit 3: Volume Decrement.
    ZBTN_REPORT_POWER = 1u << 1,
    ZBTN_REPORT_VOL_UP = 1u << 2,
    ZBTN_REPORT_VOL_DOWN = 1u << 3,
    ZBTN_DEFAULT_HOLD_MS = 80u,
    ZBTN_DEFAULT_GAIN_PCT = 5u, // < 10% low-gain cap; speaker driver not adapted.
};

struct zorn_buttons_hw {
    struct br_arbiter arb;
    volatile uint32_t *obs;
    volatile uint32_t *chn;
    volatile uint32_t *intr;
    volatile uint32_t *pdc;
    uint32_t apids;
    int pon_apid;
    int gpio_apid;
    uint32_t pdc_version;
    uint32_t spurious_streak;
};

static inline volatile uint32_t *
zorn_buttons_apid_reg(const struct zorn_buttons_hw *hw, int apid, uint32_t reg)
{
    return hw->chn + (BR_CHNL_APID_STRIDE * (uint32_t)apid + reg) / 4;
}

static inline int
zorn_buttons_find_apid(const struct zorn_buttons_hw *hw, uint32_t ppid)
{
    int found = -1;
    for (uint32_t i = 0; i < hw->apids; ++i) {
        uint32_t map = hw->arb.core[(BR_APID_MAP + 4 * i) / 4];
        if (!map || ((map >> 8) & 0xfffu) != ppid)
            continue;
        int irq_owner = (int)((map >> 24) & 1u);
        if (irq_owner && (hw->arb.cnfg[(BR_CNFG_OWNER + 4 * i) / 4] & 7u) == hw->arb.ee)
            found = (int)i;
    }
    return found;
}

static inline int
zorn_buttons_arm_peripheral(const struct zorn_buttons_hw *hw, int apid, uint8_t bits)
{
    uint8_t type = 0, high = 0, low = 0;
    int rc = br_read8(hw->obs, &hw->arb, apid, ZBTN_SET_TYPE, &type);
    if (!rc) rc = br_read8(hw->obs, &hw->arb, apid, ZBTN_POL_HIGH, &high);
    if (!rc) rc = br_read8(hw->obs, &hw->arb, apid, ZBTN_POL_LOW, &low);
    if (!rc) rc = br_write8(hw->chn, apid, ZBTN_SET_TYPE, (uint8_t)(type | bits));
    if (!rc) rc = br_write8(hw->chn, apid, ZBTN_POL_HIGH, (uint8_t)(high | bits));
    if (!rc) rc = br_write8(hw->chn, apid, ZBTN_POL_LOW, (uint8_t)(low | bits));
    if (!rc) rc = br_write8(hw->chn, apid, ZBTN_LATCHED_CLR, bits);
    if (!rc) rc = br_write8(hw->chn, apid, ZBTN_EN_SET, bits);
    if (!rc) *zorn_buttons_apid_reg(hw, apid, ZBTN_ACC_ENABLE) = 1u;
    return rc;
}

static inline void
zorn_buttons_enable_pdc(struct zorn_buttons_hw *hw)
{
    hw->pdc_version = hw->pdc[ZBTN_PDC_VERSION / 4];
    if (hw->pdc_version >= 0x30200u) {
        hw->pdc[(ZBTN_PDC_CFG + 4 * ZBTN_PDC_PIN) / 4] = (1u << 3) | 4u;
    } else {
        hw->pdc[(ZBTN_PDC_CFG + 4 * ZBTN_PDC_PIN) / 4] = 4u;
        hw->pdc[(ZBTN_PDC_ENABLE_BANK + 4 * (ZBTN_PDC_PIN / 32u)) / 4] |= 1u << (ZBTN_PDC_PIN % 32u);
    }
}

static inline uint32_t
zorn_buttons_read_pressed(const struct zorn_buttons_hw *hw)
{
    uint8_t pon = 0, gpio = 0xffu;
    uint32_t mask = 0;
    if (hw->pon_apid >= 0 && !br_read8(hw->obs, &hw->arb, hw->pon_apid, ZBTN_RT_STS, &pon)) {
        if (pon & ZBTN_POWER_BIT) mask |= ZBTN_REPORT_POWER;
        if (pon & ZBTN_RESIN_BIT) mask |= ZBTN_REPORT_VOL_DOWN;
    }
    if (hw->gpio_apid >= 0 && !br_read8(hw->obs, &hw->arb, hw->gpio_apid, ZBTN_RT_STS, &gpio)) {
        if (!(gpio & ZBTN_GPIO_BIT)) mask |= ZBTN_REPORT_VOL_UP;
    }
    return mask;
}

// Primary IRQ handler: clears arbiter + peripheral latches and returns bitmask
// of buttons that fired (or 0 if spurious). Masks PDC pin after 1000 spurious IRQs.
static inline uint32_t
zorn_buttons_ack_irq(struct zorn_buttons_hw *hw, uint32_t *other_cleared, int *storm_masked)
{
    uint32_t fired = 0;
    bool ours = false;
    for (uint32_t word = 0; word * 32u < hw->apids; ++word) {
        uint32_t pending = hw->intr[word];
        while (pending) {
            int apid = (int)(word * 32u + (uint32_t)__builtin_ctz(pending));
            pending &= pending - 1u;
            if (apid != hw->pon_apid && apid != hw->gpio_apid) {
                *zorn_buttons_apid_reg(hw, apid, ZBTN_IRQ_CLEAR) = 0xffu;
                if (other_cleared) *other_cleared += 1u;
                continue;
            }
            uint32_t status = *zorn_buttons_apid_reg(hw, apid, ZBTN_IRQ_STATUS);
            *zorn_buttons_apid_reg(hw, apid, ZBTN_IRQ_CLEAR) = status;
            if (status)
                br_write8(hw->chn, apid, ZBTN_LATCHED_CLR, (uint8_t)status);
            if (apid == hw->pon_apid) {
                if (status & ZBTN_POWER_BIT) fired |= ZBTN_REPORT_POWER;
                if (status & ZBTN_RESIN_BIT) fired |= ZBTN_REPORT_VOL_DOWN;
            } else if (status & ZBTN_GPIO_BIT) {
                fired |= ZBTN_REPORT_VOL_UP;
            }
            ours = true;
        }
    }
    if (!ours) {
        if (++hw->spurious_streak >= 1000u) {
            hw->pdc[(ZBTN_PDC_CFG + 4 * ZBTN_PDC_PIN) / 4] = 4u;
            if (storm_masked) *storm_masked = 1;
        }
        return 0;
    }
    hw->spurious_streak = 0;
    return fired;
}

#endif
