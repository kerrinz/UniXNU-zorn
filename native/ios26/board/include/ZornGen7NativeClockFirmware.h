/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_FIRMWARE_H
#define ZORN_GEN7_NATIVE_CLOCK_FIRMWARE_H
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSObject.h>
#include <stddef.h>
#include <stdint.h>
namespace ZornGen7Clock {
class NativeClockHardware;
class NativeClockRegistry;
class NativeClockRoot;
struct NativeClockRegistrationName;
// Kernel-private records made by the actual Darwin metadata producer. These
// are native objects, never Linux pointers, ADT carriers or hardware grants.
enum class ClockPropertyState : uint32_t { Unobserved, Absent, Present };
struct NativeClockFirmwareNode;
struct NativeClockFirmwareSpecifier {
    const NativeClockFirmwareNode *provider;
    const uint32_t *arguments;
    size_t argument_count;
};
struct NativeClockFirmwareNode {
    const NativeClockFirmwareNode *parent; // null is the actual root node
    ClockPropertyState clocks_state, ranges_state;
    const NativeClockFirmwareSpecifier *clocks;
    size_t clock_count;
    const char *const *clock_names;
    const size_t *name_extents;
    size_t name_count;
    uint32_t clock_cells;
    OSObject *lifetime; // Owns this immutable node and every borrowed property.
    const char *full_name;size_t full_name_extent; // Actual native node path, used by indexed of_clk_get.
};
struct NativeClockFirmwareConsumer {
    ClockPropertyState node_state;
    const NativeClockFirmwareNode *node;
    const char *device_id; // observed null matches Linux dev == null
    size_t device_id_extent;
    OSObject *lifetime;
};
// Only positive actual native HW observations. Omitted indices are unobserved,
// never absent/NULL and never a full provider-probe qualification.
struct NativeClockObservedHardware {uint32_t index;NativeClockHardware *hardware;};
enum class NativeClockProviderKind : uint32_t { Simple, OneCell, Qcom };
enum class ClockNamespaceAssessment : uint32_t {
    InputUnavailable, NativeAllocationRefused, RecordPublished
};
// Namespace registration owns actual provider/lookup records, not fabricated
// provider results. Caller enters under the same CCF prepare gate. Actual
// metadata and HW arrays remain immutable and owner-retained through failure.
// The owning board object pins this namespace before the first registration;
// there is no unregister/free/stop or hardware-access operation here.
class NativeClockFirmwareNamespace final {
public:
    explicit NativeClockFirmwareNamespace(IORecursiveLock *prepare) : gate_(prepare) {}
    ClockNamespaceAssessment publishProvider(const NativeClockFirmwareNode &,
        NativeClockProviderKind, NativeClockHardware *const *, size_t, OSObject &, NativeClockHardware *const *regmap = nullptr, size_t regmap_count = 0);
    ClockNamespaceAssessment publishObservedProvider(const NativeClockFirmwareNode &,
        const NativeClockObservedHardware *,size_t,OSObject &);
    ClockNamespaceAssessment publishClkdev(const char *device_id, size_t device_extent,
        const char *connection_id, size_t connection_extent, NativeClockHardware &, OSObject &);
    NativeClockFirmwareNamespace(const NativeClockFirmwareNamespace &) = delete;
    NativeClockFirmwareNamespace &operator=(const NativeClockFirmwareNamespace &) = delete;
private:
    friend class NativeClockRegistry;
    friend class NativeClockRoot;
    struct Provider;
    struct Clkdev;
    struct Lookup { bool returned; int32_t source_status; NativeClockHardware *hardware; };
    IORecursiveLock *const gate_;
    Provider *providers_ = nullptr;
    Clkdev *clkdev_ = nullptr, **clkdev_tail_ = &clkdev_;
    bool retained_failure_ = false;
    static bool span(const void *, size_t, size_t, size_t);
    static bool text(const char *, size_t);
    static bool equal(const char *, size_t, const char *, size_t);
    static bool normal();
    bool held() const;
    bool parse(const NativeClockFirmwareConsumer &, const NativeClockRegistrationName &,
        int32_t, const NativeClockFirmwareSpecifier *&, bool &found) const;
    Lookup provider(const NativeClockFirmwareSpecifier &) const;
    Lookup legacy(const NativeClockFirmwareConsumer &, const NativeClockRegistrationName &) const;
    Lookup lookup(const NativeClockFirmwareConsumer *, const NativeClockRegistrationName &, int32_t) const;
};
}
#endif
