/* SPDX-License-Identifier: GPL-2.0-only */
// Included before ZornGen7DarwinBoardOwner::Storage in that same translation unit.
namespace {
struct IrisSupplyStorage26 {
    enum State { Empty, Prepared, Transition, Enabled, Disabled, Retired, Retained };
    struct Rail {
        ZornGen7Rpmh::NativeOwnedArcCore *core = nullptr;
        ZornGen7Rpmh::NativeCoreConsumer consumer{};
        ZornGen7Rpmh::NativeOwnedArcEnable *enable = nullptr;
        ZornGen7Rpmh::NativeOwnedArcVoltage *raise = nullptr, *lower = nullptr;
        ZornGen7Rpmh::UncoupledArcCoreDisable *disable[3]{};
        size_t depth = 0;
        State state = Empty;
    } rails[3];
    // Rail 2 cannot be withdrawn while MVS0C is running or its state is unknown.
    bool controllerOwnsParent = false;
    IOService *clock = nullptr, *domain = nullptr;
    bool attempted = false, ready = false, busy = false, retained = false;
};
}
