// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchEventService26.h"
#include "ZornUiScenePlan269.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/OSAtomic.h>

class ZornUiSwipeService26 final : public ZornTouchEventService26 {
    OSDeclareDefaultStructors(ZornUiSwipeService26);
public:
    bool hasSubscriber() {
        if (!_clientLock || !_clients || !acceptingFrames()) return false;
        IOLockLock(_clientLock);
        const bool present = handleIsOpenLocked(nullptr);
        IOLockUnlock(_clientLock);
        return present;
    }
protected:
    OSString *getTransport() override { return OSString::withCString("Virtual").detach(); }
    OSString *getProduct() override { return OSString::withCString("K80 UI swipe (synthetic)").detach(); }
};
OSDefineMetaClassAndStructors(ZornUiSwipeService26, ZornTouchEventService26);

namespace {
struct ZornUiSwipeBackend26 {
    ZornUiSwipeService26 &service;
    uint64_t nowMs() {
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns / 1000000;
    }
    bool ready() { return service.hasSubscriber(); }
    uint32_t send(const ZornContacts::Frame &frame) { return uint32_t(service.submitFrame(frame)); }
    void sleepMs(uint32_t ms) { IOSleep(ms); }
};

}

#ifndef ZORN_SWIPE_BENCH
static char zornUiSwipeLine26[160];
static uint32_t zornUiSwipeState26;
namespace {
void zorn26_ui_swipe_worker(void *, wait_result_t) {
    IOSleep(75000);
    IOService *platform = IOService::getPlatform();
    if (!platform) {
        snprintf(zornUiSwipeLine26, sizeof(zornUiSwipeLine26), "K80 UISWIPE no_platform\r\n");
        __atomic_store_n(&zornUiSwipeState26, 2u, __ATOMIC_RELEASE);
        (void)thread_terminate(current_thread());
        return;
    }
    auto *service = new ZornUiSwipeService26;
    bool initialized = service && service->init();
    bool attached = initialized && service->attach(platform);
    bool started = attached && service->start(platform);
    if (started) {
        service->registerService();
        ZornUiSwipeBackend26 io{*service};
        const auto r = ZornUiScene269::run(io);
        snprintf(zornUiSwipeLine26, sizeof(zornUiSwipeLine26),
            "K80 UISWIPE outcome=%u polls=%u att=%u ret=%u first=%08x lift=%08x ms=%u\r\n",
            unsigned(r.outcome), r.polls, r.attempted, r.returned, r.firstRaw, r.liftRaw, r.elapsedMs);
        service->release();
    } else {
        if (attached) service->detach(platform);
        OSSafeReleaseNULL(service);
        snprintf(zornUiSwipeLine26, sizeof(zornUiSwipeLine26), "K80 UISWIPE start_failed\r\n");
    }
    __atomic_store_n(&zornUiSwipeState26, 2u, __ATOMIC_RELEASE);
    (void)thread_terminate(current_thread());
}
}

static void zorn26_ui_swipe_schedule() {
    uint32_t zero = 0;
    if (!__atomic_compare_exchange_n(&zornUiSwipeState26, &zero, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(zorn26_ui_swipe_worker, nullptr, &thread) == KERN_SUCCESS && thread != THREAD_NULL)
        thread_deallocate(thread);
}
#endif
