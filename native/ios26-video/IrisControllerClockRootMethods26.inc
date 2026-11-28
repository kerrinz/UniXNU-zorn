/* SPDX-License-Identifier: GPL-2.0-only */
struct IrisControllerClocks;
IrisControllerClocks *irisControllerClocks_ = nullptr;
bool bindIrisControllerClocks26(const NativeClockFirmwareNode &, const NativeClockFirmwareNode &,
                                IORecursiveLock *, OSObject &);
IOReturn enableIrisControllerClocks26(IORecursiveLock *, bool &cleanFailure, int32_t &sourceError);
bool releaseIrisControllerClocks26(IORecursiveLock *);
IOReturn enableIrisHardwareClock26(IORecursiveLock *, bool &cleanFailure, int32_t &sourceError);
bool releaseIrisHardwareClock26(IORecursiveLock *);
IOReturn setIrisStartupRate26(IORecursiveLock *, int32_t &raw, uint64_t &ccfRate);
