// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "ZornScreenProbeSync401.h"
#include "ZornScanoutTrace348.h"
#include "ZornSustainedScanout400.h"
#include "record-identity/ZornPlatformRecordIdentity26.h"

namespace Clock = ZornScreenProbeSync401;
namespace R = ZornScanoutTrace348;
constexpr uint64_t OperationUs = ZornSustainedScanout400::DurationUs +
                                 ZornSustainedScanout400::WatchReserveUs;
uint64_t ticks = 30'000'000'000ULL, delayedByUs = 0;
uint32_t ready = 1;
bool desktop = true, closeDuringWait = false;

static uint64_t mach_absolute_time() { return ticks; }
static void absolutetime_to_nanoseconds(uint64_t from, uint64_t *ns) { *ns = from; }
static bool zorn26_ui_desktop_ready272() { return desktop; }
static void IOSleep(unsigned ms)
{
    ticks += uint64_t(ms) * 1'000'000 + delayedByUs * 1000;
    if (closeDuringWait) __atomic_store_n(&ready, 2u, __ATOMIC_RELEASE);
}

struct Request {
    const void *newptr = nullptr;
    unsigned writes = 0;
    Clock::Plan plan;
};
#define SYSCTL_HANDLER_ARGS (void *oidp, void *arg1, int arg2, Request *req)
static int SYSCTL_OUT(Request *req, const void *plan, size_t bytes)
{
    assert(bytes == sizeof(req->plan));
    memcpy(&req->plan, plan, bytes);
    ++req->writes;
    return 0;
}
#include "sysctl.inc"

static bool schedule(uint64_t deadline, const uint32_t &publication)
{
    constexpr uint64_t operationUs = OperationUs;
    uint32_t out[R::Words]{};
    [&] {
#include "schedule.inc"
        out[R::Status] = R::Active;
    }();
    return out[R::Status] == R::Active;
}

int main()
{
    Request reader;
    assert(zornScreenProbeWindow401(nullptr, nullptr, 0, &reader) == ENOENT && reader.writes == 0);
    const auto start = ticks;
    assert(!schedule(start + (OperationUs + Clock::LeadUs - 1) * 1000, ready));
    assert(!scanoutPlanPublished401);
    assert(schedule(start + (OperationUs + Clock::LeadUs + 1) * 1000, ready));
    assert(ticks == start + Clock::LeadUs * 1000);
    assert(zornScreenProbeWindow401(nullptr, nullptr, 0, &reader) == 0 && reader.writes == 1);
    assert(reader.plan.plannedUs == ticks / 1000);
    assert(memcmp(reader.plan.bootTag, kZornPlatformRecordTrial, sizeof(reader.plan.bootTag)) == 0);
    reader.newptr = &reader.plan;
    assert(zornScreenProbeWindow401(nullptr, nullptr, 0, &reader) == EPERM && reader.writes == 1);
    assert(!schedule(ticks + (OperationUs + Clock::LeadUs + 1) * 1000, ready));
    assert(scanoutPlan401.plannedUs == reader.plan.plannedUs);
    assert(Clock::valid(reader.plan, reader.plan.plannedUs - Clock::LeadUs));
    assert(Clock::valid(reader.plan, reader.plan.plannedUs + Clock::LateUs));
    assert(!Clock::valid(reader.plan, reader.plan.plannedUs + Clock::LateUs + 1));
    assert(!Clock::valid(reader.plan, reader.plan.plannedUs - Clock::MaxFutureUs - 1));
    reader.plan.size--;
    assert(!Clock::valid(reader.plan, reader.plan.plannedUs));

    __atomic_store_n(&scanoutPlanPublished401, 0u, __ATOMIC_RELAXED);
    delayedByUs = Clock::LateUs + 1;
    assert(!schedule(ticks + (OperationUs + Clock::LeadUs + delayedByUs + 1) * 1000, ready));
    __atomic_store_n(&scanoutPlanPublished401, 0u, __ATOMIC_RELAXED);
    delayedByUs = 0;
    closeDuringWait = true;
    assert(!schedule(ticks + (OperationUs + Clock::LeadUs + 1) * 1000, ready));
    assert(ready == 2);
    puts("PASS real board schedule, read-only boot tag, expiry, deadline and publication close");
}
