/* SPDX-License-Identifier: GPL-2.0-only */
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include "../IrisProbeSerial26.h"
#include "../../ios26-serial270/ZornCdcLate270.h"

using IOReturn = int;
using wait_result_t = int;
using thread_t = int;
constexpr int kIOReturnSuccess = 0, KERN_SUCCESS = 0, THREAD_NULL = 0;
struct OSObject {};
struct IORegistryEntry : OSObject {};
using Worker = void (*)(void *, wait_result_t);
static Worker worker;
static void *context;
static bool canStart;
static int handles, terminated;
static char message[256];
static int kernel_thread_start(Worker callback, void *arg, thread_t *handle)
{
    if (!canStart) return 1;
    worker = callback;
    context = arg;
    *handle = ++handles;
    return 0;
}
static void thread_deallocate(thread_t thread) { assert(thread == 1); --handles; }
static int current_thread() { return 1; }
static int thread_terminate(thread_t) { return ++terminated; }
static bool IORecursiveLockHaveLock(bool *gate) { return *gate; }
static void IOLog(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
}
struct ZornGen7DarwinBoardOwner {
    bool locked = true;
    IORegistryEntry root;
    OSObject owner;
    struct Storage {
        struct { bool *startup; } gates;
        struct { bool provider_bound; } iris_interface;
        IORegistryEntry *native_cx_root;
        struct { OSObject *treeOwner; bool startupAttempted; } iris_resources;
    } storage{{&locked}, {true}, &root, {&owner,false}}, *storage_ = &storage;
    int refs = 1, failAt = 0, calls = 0;
    void retain() { ++refs; }
    void release() { --refs; }
    int call(int index) {
        auto sample = zorn26_iris_probe_snapshot();
        assert(!sample.returned && strcmp(sample.stage, "thread-start"));
        if (index == 14) assert(!strcmp(sample.stage, "hardware-and-irq"));
        assert(!locked && ++calls == index);
        return index == failAt ? 0x1234 : 0;
    }
    int prepareIrisResources26(IORegistryEntry &r, OSObject &o, int32_t *stepOut = nullptr)
    {
        (void)stepOut; assert(&r == &root && &o == &owner); return call(1); }
    int prepareIrisSuppliesFromResources26(int32_t * = nullptr) { return call(2); }
    int prepareIrisMmcxRail26() { return call(3); }
    int prepareIrisPllClocks26() { return call(4); }
    int prepareIrisInterface26() { return call(5); }
    int prepareIrisRcgClocks26() { return call(6); }
    int prepareIrisDividerClocks26() { return call(7); }
    int prepareIrisBranchClocks26() { return call(8); }
    int initializeIrisClockParents26(int32_t &err) { err = -9; return call(9); }
    int registerIrisRcgClocks26(int32_t &err, int32_t * = nullptr) { err = -10; return call(10); }
    int registerIrisDividerClocks26(int32_t &err) { err = -11; return call(11); }
    int registerIrisBranchClocks26(int32_t &err) { err = -12; return call(12); }
    bool parentEnabled = false;
    int enableIrisSupply26(unsigned rail, int32_t &err) {
        assert(rail == 2 && !parentEnabled);
        err = -13;
        int status = call(13);
        parentEnabled = !status;
        return status;
    }
    int powerIrisHardware26(int32_t &err) { assert(parentEnabled); err = -14; return call(14); }
    int unwindIrisHardwareBeforeFirmware26() { return call(15); }
    int unwindIrisControllerBeforeHardware26() { return call(16); }
    int disableIrisSupplyAfterQuiescence26(unsigned rail, int32_t &err) {
        assert(rail == 2 && parentEnabled);
        err = -17;
        int status = call(17);
        if (!status) parentEnabled = false;
        return status;
    }
    int disableIrisInterfaceAfterQuiescence26(int32_t &err) { assert(!parentEnabled); err = -18; return call(18); }
#include "../IrisStartupMethods26.inc"
    void schedule() { scheduleIrisProbeLocked26(); }
};
#include "../IrisStartupSequence26.inc"
#include "../IrisStartupOwner26.inc"
// Exercise the same completion and pending contract as the real bulk-IN loop.
struct Wire {
    IrisProbeSerial26::Late late;
    uint8_t tag[16]{0x01, 0xab};
    unsigned cadenceBytes = UINT32_MAX;
    static unsigned poll(void *context, char *text, unsigned cap, unsigned slot) {
        auto &w = *static_cast<Wire *>(context);
        return w.late.next(text, cap, slot, w.tag, [&](char *dst, unsigned available, unsigned seq) {
            assert(seq == slot && available == ZornCdcFrame201 - IrisProbeSerial26::rowCapacity);
            if (w.cadenceBytes <= available) memset(dst, 'C', w.cadenceBytes);
            return w.cadenceBytes;
        });
    }
};

static void checkWire() {
    irisProbeReport26 = {};
    Wire wire;
    ZornCdcStream201 stream{};
    auto next = [&](bool busy, unsigned bytes) {
        return zorn_cdc_next270(&stream, true, busy, bytes, Wire::poll, &wire);
    };
    assert(next(false, 0) == 1);
    assert(!strcmp(stream.bytes, "K80 IRIS26 01ab0000000000000000000000000000 0 not-scheduled pending\r\n"));
    irisProbeReport26.enter("hardware-and-irq");
    const unsigned originalLength = stream.length;
    assert(next(true, 0) == 0 && next(false, stream.length - 1) == 0);
    assert(stream.frames == 1 && stream.length == originalLength);
    assert(next(false, stream.length) == 0);
    wire.cadenceBytes = ZornCdcFrame201 - IrisProbeSerial26::rowCapacity;
    assert(next(false, stream.length) == 1);
    for (unsigned i = 0; i < wire.cadenceBytes; ++i) assert(stream.bytes[i] == 'C');
    assert(strstr(stream.bytes + wire.cadenceBytes, " 1 hardware-and-irq pending\r\n"));
    irisProbeReport26.finish("hardware-and-irq", 0xe00002d8u, -14);
    wire.cadenceBytes = UINT32_MAX;
    assert(next(false, stream.length) == 1);
    assert(strstr(stream.bytes, " 2 hardware-and-irq returned e00002d8 -14\r\n"));
    assert(next(false, stream.length) == 0 && stream.frames == 3);
    assert(stream.total <= 3 * ZornCdcFrame201);
    wire.cadenceBytes = 0;
    assert(next(false, stream.length) == -1); // Preserve a real producer failure.
    char full[8] = "abcdef";
    assert(IrisProbeSerial26::append(full, 6, sizeof(full), 3, wire.tag, zorn26_iris_probe_snapshot()) == 6);
    assert(!strcmp(full, "abcdef"));
}

int main()
{
    ZornGen7DarwinBoardOwner absent;
    absent.storage.iris_interface.provider_bound = false;
    absent.schedule();
    assert(!absent.storage.iris_resources.startupAttempted && !worker);
    ZornGen7DarwinBoardOwner failed;
    failed.schedule();
    assert(failed.refs == 1 && failed.storage.iris_resources.startupAttempted && !worker);
    assert(zorn26_iris_probe_snapshot().returned && zorn26_iris_probe_snapshot().status == 1);
    canStart = true;
    failed.schedule();
    assert(!worker);
    for (int fail = 0; fail <= 18; ++fail) {
        irisProbeReport26 = {}; // New boot in the fixture.
        ZornGen7DarwinBoardOwner board;
        board.failAt = fail;
        board.schedule();
        assert(!handles && worker && context == &board && board.refs == 2 && !board.calls);
        board.schedule();
        assert(board.refs == 2);
        board.locked = false;
        worker(context, 0);
        auto sample = zorn26_iris_probe_snapshot();
        assert(sample.returned && sample.status == (fail ? 0x1234u : 0));
        assert(board.calls == (fail ? fail : 18) && board.refs == 1 && terminated == fail+1);
        assert(strstr(message, fail ? "status=0x1234" : "pre-firmware-probe-complete status=0x0"));
        if (fail == 14) assert(strstr(message, "hardware-and-irq status=0x1234 source=-14"));
        if (fail == 15) assert(strstr(message, "hardware-release status=0x1234 source=-2147483648"));
        worker = nullptr;
    }
    checkWire();
    puts("passed: boot-tagged CDC pending/returned records, unchanged in-flight buffer and bounded text frames");
    puts("passed: one-shot board scheduling, retained inputs, 18 ordered stages and every first-error boundary");
}
