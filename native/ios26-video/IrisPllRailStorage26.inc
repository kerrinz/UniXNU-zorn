/* SPDX-License-Identifier: GPL-2.0-only */
namespace {
struct IrisPllRailStorage26 {
    ZornGen7Rpmh::NativeOwnedArcCore *core=nullptr;
    ZornGen7Rpmh::NativeCoreConsumer consumer{};
    ZornGen7Rpmh::NativeVddRail *rail=nullptr;
    ZornGen7Rpmh::NativeVddClassVote *vote=nullptr;
    // Actual private NativeGmuPhysicalClockBindings::Class allocation. Its
    // type is accessible only to the existing friend board owner below.
    void *class_storage=nullptr;
    bool attempted=false,ready=false,published=false,retired=false,retained=false;
};
}
