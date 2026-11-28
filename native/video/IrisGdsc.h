/* SPDX-License-Identifier: GPL-2.0-only */
/* Adapted from MiCode gdsc-regulator.c, d9e81e6bcc4a.
 * Direct toggle + retain-regs + CFG_GDSCR branch used by K80 MVS0/MVS0C.
 * Parent regulator references and interface clocks belong to the board owner;
 * this is the register backend, not a substitute for regulator aggregation.
 * The caller serializes every operation and keeps those dependencies live.
 * Bus read/write address offsets are relative to the domain's GDSCR. */
#ifndef IRIS_GDSC_H
#define IRIS_GDSC_H
#include <stdint.h>

namespace IrisGdsc {
enum Status : int { Ok=0, Invalid=-22, Busy=-16, TimedOut=-110 };
constexpr uint32_t TimeoutUs=1500;
constexpr uint32_t Collapse=1, Hardware=2, Override=4, Retain=1u<<11;
constexpr uint32_t PowerDown=1u<<15, PowerUp=1u<<16;

template<class Bus> class Domain final {
    Bus &bus_;
    bool initialized_=false, enabled_=false, hardware_=false, failed_=false;
    const bool supportsHardware_;
    int poll(bool on) {
        for (unsigned remaining=TimeoutUs; remaining; --remaining) {
            if (bus_.read(4)&(on?PowerUp:PowerDown)) return Ok;
            bus_.delay(1);
        }
        // Source check_gdsc_status: without a separate hw_ctrl register,
        // retain two diagnostic control reads and one delay, not a retry.
        (void)bus_.read(0); bus_.delay(TimeoutUs); (void)bus_.read(0);
        failed_=true;
        return TimedOut;
    }
public:
    Domain(Bus &bus, bool supportsHardware):bus_(bus),supportsHardware_(supportsHardware){}
    Domain(const Domain &)=delete;
    Domain &operator=(const Domain &)=delete;
    int initialize() {
        if (initialized_ || failed_) return Invalid;
        uint32_t control=bus_.read(0)&~(Hardware|Override);
        // No clk-dis-wait-val property: preserve its actual bits.
        bus_.write(0,control);
        enabled_=!(bus_.read(0)&Collapse);
        if (enabled_) {
            control=bus_.read(0);
            if (!(control&Retain)) bus_.write(0,control|Retain);
        }
        hardware_=(bus_.read(0)&Hardware)!=0;
        initialized_=true;
        return Ok;
    }
    int enable() {
        if (!initialized_ || failed_) return Invalid;
        if (bus_.read(0)&Hardware) return Busy;
        uint32_t control=bus_.read(0)&~Collapse;
        bus_.write(0,control);
        (void)bus_.read(0); bus_.delay(1);
        const int status=poll(true);
        if (status) return status;
        if (!(control&Retain)) bus_.write(0,control|Retain);
        bus_.delay(1); bus_.delay(1);
        enabled_=true;
        return Ok;
    }
    int setHardwareControl(bool enable) {
        if (!initialized_ || failed_ || !supportsHardware_) return Invalid;
        uint32_t control=bus_.read(0);
        control=enable?(control|Hardware):(control&~Hardware);
        bus_.write(0,control);
        (void)bus_.read(0); bus_.delay(1);
        if (!enable && enabled_) {
            const int status=poll(true);
            if (status) return status;
        }
        hardware_=enable;
        return Ok;
    }
    // Only after the owner has stopped firmware/DMA, clocks and children, with
    // the parent supply and register interface still held. Not error recovery.
    int disableAfterQuiescence() {
        if (!initialized_ || failed_ || !enabled_) return Invalid;
        // The owner must first complete the source switch back to SW mode.
        if (hardware_) return Busy;
        bus_.delay(1);
        bus_.write(0,bus_.read(0)|Collapse);
        (void)bus_.read(0); bus_.delay(1);
        const int status=poll(false);
        if (status) return status;
        enabled_=false;
        return Ok;
    }
    bool logicalEnabled() const { return enabled_; }
    bool hardwareControl() const { return hardware_; }
    bool uncertain() const { return failed_; }
};
}
#endif
