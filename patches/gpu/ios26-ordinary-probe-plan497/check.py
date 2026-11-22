#!/usr/bin/env python3
"""Exercise the scheduler and read-only sysctl extracted from the linked source."""
from pathlib import Path
import subprocess
import sys

source, output = map(Path, sys.argv[1:])
native = (source / 'ZornUiSceneService269.cpp').read_text()
start = native.index('    // The retained ScreenProbe opener')
end = native.index('    namespace Live =', start)
schedule = native[start:end]
start = native.index('extern "C" int zorn26_screen_probe_window450')
sysctl = native[start:native.index('\nextern "C" bool zorn26_scanout_loss_snapshot431', start)]
assert native.index('!port.readIntf(P::TearSyncVsync') < native.index(schedule)
assert native.index('context{port, publication, deadline, reserve, readyCopy}') > native.index(schedule)
output.mkdir(parents=True, exist_ok=True)
unit = output / 'ordinary-probe-plan.cpp'
unit.write_text('''#include "ZornScreenProbeSync401.h"
#include "ZornScreenProbeLaunch448.h"
#include "record-identity/ZornPlatformRecordIdentity26.h"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
namespace Sync401 = ZornScreenProbeSync401;
Sync401::Plan scanoutPlan401{};
uint32_t scanoutPlanPublished401 = 0, publication = 1;
unsigned stage449 = 0, polls = 0, planEvent = 0;
uint64_t ticks = 124'000'000'000ULL, oversleep = 0;
bool closeDuringWait = false, copyLost = false, stuckClock = false;
static void screenDisplayStage449(unsigned stage) { stage449 = stage; }
static void planEvent448(uint64_t unique, unsigned event) { assert(unique == 73); planEvent = event; }
static uint64_t mach_absolute_time() { return ticks; }
static void absolutetime_to_nanoseconds(uint64_t value, uint64_t *result) { *result = value; }
static unsigned ordinaryCopySnapshot474() { return copyLost ? 3 : 4; }
static bool ordinaryWindow474(unsigned alive, uint64_t now, uint64_t deadline, uint64_t reserve) {
    return alive == 1 && now < deadline && reserve <= deadline - now;
}
struct Port {
    uint64_t nowUs() const { return ticks / 1000; }
    void delayMs(unsigned ms) {
        assert(ms > 0 && ms <= 250);
        if (!stuckClock) ticks += uint64_t(ms) * 1000000 + oversleep;
        ++polls;
        if (closeDuringWait) publication = 2;
    }
} port;
struct Request {
    const void *newptr = nullptr;
    void *oldptr = this;
    void *p = this;
    unsigned writes = 0;
    int error = 0;
    Sync401::Plan plan;
};
static uint64_t proc_uniqueid(const void *) { return 73; }
#define SYSCTL_HANDLER_ARGS (void *oidp, void *arg1, int arg2, Request *req)
static int SYSCTL_OUT(Request *req, const void *data, size_t len) {
    if (req->error) return req->error;
    assert(len == sizeof(req->plan));
    std::memcpy(&req->plan, data, len);
    ++req->writes;
    return 0;
}
''' + sysctl + '''
static constexpr uint64_t operationUs = 55000000, requiredUs = operationUs + 2000000;
static bool schedule(uint64_t deadline) {
    const uint64_t reserve = requiredUs * 1000;
    const unsigned readyCopy = 4;
    bool admitted = false;
    [&] {
''' + schedule + '''
        admitted = true;
    }();
    return admitted;
}
static void reset() {
    ticks = 124'000'000'000ULL;
    scanoutPlanPublished401 = stage449 = polls = oversleep = 0;
    publication = 1;
    closeDuringWait = copyLost = stuckClock = false;
}
int main() {
    Request request;
    assert(zorn26_screen_probe_window450(nullptr, nullptr, 0, &request) == ENOENT);
    assert(planEvent == ZornScreenPlanWaiting448);
    uint64_t start = ticks;
    assert(!schedule(start + (Sync401::LeadUs + requiredUs - 1) * 1000));
    assert(!scanoutPlanPublished401 && polls == 0);
    assert(schedule(start + (Sync401::LeadUs + requiredUs + 1) * 1000));
    assert(stage449 == ZornScreenDisplayPublicationLive449 && polls == 40);
    assert(zorn26_screen_probe_window450(nullptr, nullptr, 0, &request) == 0);
    assert(planEvent == ZornScreenPlanDelivered448 && request.writes == 1);
    assert(request.plan.plannedUs == ticks / 1000);
    assert(std::memcmp(request.plan.bootTag, kZornPlatformRecordTrial, sizeof(request.plan.bootTag)) == 0);
    assert(Sync401::valid(request.plan, start / 1000));
    assert(!schedule(ticks + 90000000000ULL));
    request.error = EFAULT;
    assert(zorn26_screen_probe_window450(nullptr, nullptr, 0, &request) == EFAULT);
    assert(planEvent == ZornScreenPlanCopyFailed448);
    request.newptr = &request;
    assert(zorn26_screen_probe_window450(nullptr, nullptr, 0, &request) == EPERM);
    assert(request.writes == 1);

    reset();
    closeDuringWait = true;
    assert(!schedule(ticks + 90000000000ULL) && polls == 1);
    reset();
    oversleep = (Sync401::LeadUs + Sync401::LateUs) * 1000;
    assert(!schedule(ticks + 90000000000ULL));
    reset();
    copyLost = true;
    assert(!schedule(ticks + 90000000000ULL));
    reset();
    stuckClock = true;
    assert(!schedule(ticks + 90000000000ULL) && polls == 41);
    reset();
    ticks = (Sync401::BootLimitUs - Sync401::LeadUs) * 1000;
    assert(!schedule(ticks + 90000000000ULL) && !scanoutPlanPublished401);
    std::puts("PASS v497 one-shot ScreenProbe plan, timing, publication close, producer loss and read-only delivery");
}
''')
binary = output / 'ordinary-probe-plan'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',str(source.resolve()),
                str(unit),'-o',str(binary)],check=True)
subprocess.run([str(binary.resolve())],check=True)
