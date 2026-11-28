/* SPDX-License-Identifier: GPL-2.0-only */
// Requires prepared resources/supplies/PLL objects/interface consumer.
// Leaves the acquired interface power lease held for child-clock registration.
// Completion covers the two PLL parents, not the entire VIDEOCC/VPU probe.
IOReturn initializeIrisClockParents26(int32_t &sourceError);
    IOReturn powerIrisController26(int32_t &sourceError);
    IOReturn unwindIrisControllerBeforeHardware26();
    IOReturn powerIrisHardware26(int32_t &sourceError);
    IOReturn unwindIrisHardwareBeforeFirmware26();
    // One serialized receiver. The line stays masked while the caller consumes HFI.
    IOReturn waitIrisResponseIrq26(uint32_t timeoutMs, uint32_t &status);
    IOReturn retireIrisResponseIrq26();
private:
    template<class Fn> IOReturn runIrisClockOperation26(Fn operation);
    IOReturn powerIrisControllerLocked26(int32_t &sourceError);
    IOReturn unwindIrisControllerLocked26();
    IOReturn configureIrisBeforeIrq26();
    IOReturn installIrisInterruptLocked26();
    IOReturn retireIrisInterruptLocked26();
    IOReturn switchIrisHardwareDomain26(bool enable);
    // Requires published clock providers and the controller parent rail.
    // BeforeClocks is the rollback boundary before any VIDC clock or DMA starts.
    IOReturn powerIrisControllerBeforeClocks26();
    IOReturn unwindIrisControllerBeforeClocks26();
public:
