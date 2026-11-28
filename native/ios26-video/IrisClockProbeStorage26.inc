/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisPllConfiguration26.h"
#include "IrisVidcReset26.h"
#include "IrisGdsc26.h"
#include <mach/semaphore.h>
namespace {
struct IrisClockProbeStorage26 {
    enum Phase {Empty,Transition,ParentsRegistered,Retained};
    Phase phase=Empty;
    enum class ControllerPhase {Idle, BeforeClocks, ClocksEnabled, HardwareDomainEnabled, HardwareClockEnabled, RegistersConfigured, IrqReady, IrqWaiting, IrqServing, IrqRetired, ClockTransition, Uncertain};
    ControllerPhase controllerPhase=ControllerPhase::Idle;
    struct Interrupt {
        enum Delivery : unsigned { Idle, Waiting, Posted, Failed };
        semaphore_t event=nullptr;
        unsigned delivery=Idle; // Shared only with the primary interrupt handler.
        volatile void *registers=nullptr;
        uint32_t originalMask=0;
    } irq;
    int32_t startupRateError=INT32_MIN;
    uint64_t startupCcfRate=0;
    IrisGdsc26 *controllerDomain=nullptr;
    IrisGdsc26 *hardwareDomain=nullptr;
    IrisVidcReset26 resets;
    ZornLucidOle::ConfigureResult configuration[2]{},keep_clocks{};
    ZornGen7Clock::ClockCoreFactoryResult cores[2]{};
};
}
