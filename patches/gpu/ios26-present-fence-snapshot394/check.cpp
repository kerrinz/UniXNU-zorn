#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <future>
#include <mutex>
#include <thread>

using IOLock = std::mutex;
using IOReturn = int;
using thread_t = std::thread::id;
const thread_t THREAD_NULL{};
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnNotReady = 1, kIOReturnNoMemory = 2,
                   kIOReturnExclusiveAccess = 3;

static IOLock registry;
static IOLock *presentationRegistry = &registry;
static std::atomic<unsigned> registryAttempts{0}, issuerAttempts{0};

static void IOLockLock(IOLock *lock)
{
    assert(lock == &registry);
    ++registryAttempts;
    lock->lock();
}

static void IOLockUnlock(IOLock *lock) { lock->unlock(); }
static IOLock *presentationLock() { return &registry; }
static bool normal() { return true; }
static thread_t current_thread() { return std::this_thread::get_id(); }

struct Work {
    bool queued = false;
    bool bad = false;
    bool poisoned() const { return bad; }
    bool outstanding() const { return queued; }
    bool hasPendingSubmissionResources() const { return queued; }
};

struct Ring : Work {
    uint32_t issued = 7, completed = 7;
    uint32_t lastSubmitted() const { return issued; }
    uint32_t completedFence() const { return completed; }
};

struct Execution {
    struct { bool poisoned = false; } state_;
    Work vm_;
    struct Client { Work submit; } *clientState_ = nullptr;
    Execution *ringNext_ = nullptr;
};

struct ZornGen7HostRing26 {
    struct Storage {
        IOLock issuer;
        bool runtimeReady = false;
        uint32_t presentationRuntimeState = 0;
        struct { bool failed = false; uint32_t retiredFence = 0; } presentProgress;
        Ring native;
        Work runtimeVm, runtimeSubmit;
        bool appExecutionPending = false, appOperationPending = false, appOobTransition = false;
        bool kernelIoClosing = false, kernelProcessClosing = false;
        Execution *processClients = nullptr;
        void lockIssuer() { ++issuerAttempts; issuer.lock(); }
        void unlockIssuer() { issuer.unlock(); }
    };
    Storage *storage_;
    unsigned retains = 0;
    void retain() { ++retains; }
    bool bootstrapHealthy() const { return true; }
    IOReturn bindPresentationOwner();
    static uint32_t capturePresentationFence();
    static int beginPresentation(uint32_t producer);
    static void endPresentation();
};

#include "present.inc"

static bool ready(std::future<uint32_t> &call)
{
    return call.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

static bool captureDuringLease(uint32_t expectedFence)
{
    const auto registryBefore = registryAttempts.load();
    const auto issuerBefore = issuerAttempts.load();
    auto capture = std::async(std::launch::async, [] {
        // The real end routine must leave another thread's lease in place.
        ZornGen7HostRing26::endPresentation();
        return ZornGen7HostRing26::capturePresentationFence();
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!ready(capture) && registryAttempts == registryBefore) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
    const bool bypassed = ready(capture);
    if (bypassed) assert(registryAttempts == registryBefore && issuerAttempts == issuerBefore);
    ZornGen7HostRing26::endPresentation();
    assert(capture.get() == expectedFence);
    return bypassed;
}

int main()
{
    using Host = ZornGen7HostRing26;
    assert(Host::capturePresentationFence() == 0);
    assert(Host::beginPresentation(0) == 1);
    assert(!captureDuringLease(0));  // CPU-only startup serializes binding as before.

    Host::Storage storage;
    Host ring{&storage};
    assert(ring.bindPresentationOwner() == kIOReturnSuccess && ring.retains == 1);
    assert(Host::capturePresentationFence() == 0 && Host::beginPresentation(0) == 0);
    storage.runtimeReady = true;
    storage.presentationRuntimeState = 2;
    assert(Host::beginPresentation(6) == 2);
    const bool sampledDuringRead = captureDuringLease(7);
    assert(sampledDuringRead == bool(EXPECT_FAST));

    storage.native.issued = 9;
    assert(Host::capturePresentationFence() == 9);
    assert(Host::beginPresentation(7) == 0);  // Current tail remains incomplete.
    storage.native.completed = 9;
    storage.appOperationPending = true;
    assert(Host::beginPresentation(7) == 0);
    storage.appOperationPending = false;
    assert(Host::beginPresentation(10) == -1);
    assert(Host::beginPresentation(7) == 2);
    assert(captureDuringLease(9) == bool(EXPECT_FAST));

    // A submitter owns issuer. The old copy fence must have been cleared
    // before unlock, so admission still waits for the current publication.
    storage.lockIssuer();
    const auto issued = issuerAttempts.load();
    auto next = std::async(std::launch::async, [] { return Host::capturePresentationFence(); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (issuerAttempts == issued && !ready(next)) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
    assert(issuerAttempts > issued && !ready(next));
    storage.native.issued = 10;
    storage.unlockIssuer();
    assert(next.get() == 10);

    storage.native.bad = true;
    assert(Host::beginPresentation(9) == -1);
    assert(Host::capturePresentationFence() == 0);
    std::printf("capture_while_GPU_copy_held=%u\n", unsigned(sampledDuringRead));
}
