// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7PresentWake384.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <functional>
#include <future>
#include <mutex>
#include <thread>

using IOReturn=int;
using thread_t=unsigned;
using event_t=const void *;
constexpr auto THREAD_NULL=0u;
constexpr auto kIOReturnNotReady=-3, kIOReturnNoMemory=-4, kIOReturnExclusiveAccess=-5, kIOReturnSuccess=0;
static std::atomic<unsigned> threadIds{0};
static thread_t current_thread() { thread_local const auto thread=++threadIds; return thread; }
static bool normal() {return true;}

struct IOLock { std::mutex mutex; std::atomic<unsigned> waiting{0}; };
static thread_local std::function<void()> failTryOnce;
static void IOLockLock(IOLock *lock) {
    ++lock->waiting; lock->mutex.lock(); --lock->waiting;
}
static bool IOLockTryLock(IOLock *lock) {
    if (lock->mutex.try_lock()) return true;
    auto hook=std::move(failTryOnce);
    failTryOnce=nullptr;
    if(hook) hook();
    return false;
}
static void IOLockUnlock(IOLock *lock) {lock->mutex.unlock();}
static IOLock registry;
static IOLock *presentationRegistry=&registry;
static IOLock *presentationLock() {return &registry;}
static ZornPresentWake384::Event presentationWake384;
static void thread_wakeup(event_t) {}
static thread_t presentationThread=THREAD_NULL;
static bool presentationIssuerHeld=false;
static uint32_t presentationTail245=0, presentationCompleted245=0, presentationCopyFence394=0;

struct Work {
    bool unhealthy=false, pending=false;
    bool poisoned() const {return unhealthy;}
    bool hasPendingSubmissionResources() const {return pending;}
    bool outstanding() const {return pending;}
};
struct Native {
    uint32_t issued=7, retired=7;
    bool unhealthy=false;
    bool poisoned() const {return unhealthy;}
    uint32_t lastSubmitted() const {return issued;}
    uint32_t completedFence() const {return retired;}
};
struct Connection {
    Connection *ringNext_=nullptr;
    struct {bool poisoned=false;} state_;
    Work vm_;
    struct {Work submit;} *clientState_=nullptr;
};
struct Storage {
    IOLock lock;
    IOLock *issuer=&lock;
    thread_t issuerThread=THREAD_NULL;
    bool presentationIssuerContended425=false;
    bool runtimeReady=true;
    uint32_t presentationRuntimeState=2;
    unsigned lastNotifiedRetirement384=0;
    bool lastNotifiedFailure384=false;
    struct {unsigned retiredFence=0; bool failed=false;} presentProgress;
    Work runtimeSubmit, runtimeVm;
    Native native;
    Connection *processClients=nullptr;
    bool appExecutionPending=false, appOperationPending=false, appOobTransition=false,
         kernelIoClosing=false, kernelProcessClosing=false;
#include "issuer.inc"
};
struct ZornGen7HostRing26 {
    Storage *storage_;
    unsigned references=0;
    bool bootstrapHealthy() const {return true;}
    void retain(){++references;}
    IOReturn bindPresentationOwner();
    static uint32_t capturePresentationFence();
    static int beginPresentation(uint32_t producer);
    static void endPresentation();
};
static ZornGen7HostRing26 *presentationOwner=nullptr;
#include "presenter.inc"

static void waitForCaller(const IOLock &lock) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!lock.waiting) {
        assert(std::chrono::steady_clock::now()<deadline);
        std::this_thread::yield();
    }
}

int main() {
    Storage issuer, other;
    ZornGen7HostRing26 owner{&issuer}, rival{&other};
    assert(owner.capturePresentationFence()==0 && owner.beginPresentation(1)==-1);
    assert(owner.beginPresentation(0)==1);
    auto binding=std::async(std::launch::async,[&]{return owner.bindPresentationOwner();});
    waitForCaller(registry);
    assert(owner.capturePresentationFence()==0);
    owner.endPresentation();
    assert(!binding.get() && owner.references==1);
    assert(rival.bindPresentationOwner()==kIOReturnExclusiveAccess && rival.references==0);

    issuer.lockIssuer();
    auto capture=std::async(std::launch::async,[&]{return owner.capturePresentationFence();});
    waitForCaller(issuer.lock);
    assert(IOLockTryLock(&registry));
    IOLockUnlock(&registry);
    const auto observed=presentationWake384.snapshot();
    auto busy=std::async(std::launch::async,[&]{return owner.beginPresentation(7);});
    assert(busy.get()==0 && presentationWake384.snapshot()==observed);
    issuer.native.issued=issuer.native.retired=8;
    issuer.unlockIssuer();
    assert(capture.get()==8 && presentationWake384.snapshot()!=observed);

    // Release exactly between the failed first try and the wait flag store.
    std::promise<void> failed, proceed;
    issuer.lockIssuer();
    auto duringTry=std::async(std::launch::async,[&] {
        failTryOnce=[&] { failed.set_value(); proceed.get_future().wait(); };
        const auto token=owner.beginPresentation(8);
        assert(token==2 && presentationIssuerHeld && presentationTail245==8 && presentationCompleted245==8);
        assert(std::async(std::launch::async,[&]{return owner.capturePresentationFence();}).get()==8);
        owner.endPresentation();
    });
    failed.get_future().wait();
    issuer.unlockIssuer();
    proceed.set_value();
    duringTry.get();

    issuer.lockIssuer();
    issuer.native.issued=9;
    issuer.unlockIssuer();
    assert(owner.beginPresentation(9)==0);
    const auto pendingEpoch=presentationWake384.snapshot();
    issuer.lockIssuer();
    issuer.native.retired=9;
    issuer.presentProgress.retiredFence=9;
    issuer.unlockIssuer();
    assert(presentationWake384.snapshot()!=pendingEpoch && owner.beginPresentation(9)==2);
    owner.endPresentation();
    assert(owner.beginPresentation(10)==-1);
    issuer.lockIssuer();
    issuer.presentProgress.failed=true;
    issuer.unlockIssuer();
    assert(owner.capturePresentationFence()==0 && owner.beginPresentation(9)==-1);
    std::puts("PASS exact latest fence, registry availability, contended release and submit race, retirement and failure");
}
