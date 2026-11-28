/* SPDX-License-Identifier: GPL-2.0-only */
// Included in the public section of the actual K80 board owner. These methods
// use its existing ARC cores, RSC transport and global VDD lock. No new backend.
// Indices: 0 VIDEOCC vdd_mm, 1 VIDEOCC vdd_mxc, 2 MVS0C parent-supply.
// prepare acquires only consumer membership/lifetimes; enable may issue RPMh.
// Clock consumers hold the MiCode runtime-resume MIN_SVS floor. Higher clock
// rates still require their own clock-rate votes before changing the clock.
IOReturn prepareIrisSupplies26(IOService &videoCc, IOService &mvs0c, int32_t *stepOut=nullptr);
// sourceError is INT32_MIN unless an underlying source operation returned an
// error. A Darwin admission/lifetime failure is reported by IOReturn itself.
IOReturn enableIrisSupply26(unsigned index, int32_t &sourceError);
// Caller must first stop the child domain/clock and prove DMA quiescence.
// This is normal release, never failure cleanup or proof of that quiescence.
IOReturn disableIrisSupplyAfterQuiescence26(unsigned index, int32_t &sourceError);
IOReturn releaseIrisSupplyConsumers26();
