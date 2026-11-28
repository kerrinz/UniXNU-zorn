// Compile with the actual driver's two synchronization methods in synchronize.inc.
#include "PersistOverlay.h"
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <future>
#include <mutex>

using IOReturn = int;
using UInt64 = uint64_t;
using IOOptionBits = unsigned;
constexpr int kIOReturnSuccess = 0, kIOReturnNotReady = -1, kIOReturnIOError = -2;
using namespace std::chrono_literals;

// The flushing thread announces whether it first tried to acquire the media
// gate or reached the UFS sync. The writer is held between its two FUA writes.
enum class FirstCall { mediaGate, backend };
static thread_local std::promise<FirstCall> *firstCall;
static void announce(FirstCall call)
{
    if (firstCall) {
        firstCall->set_value(call);
        firstCall = nullptr;
    }
}

using IOLock = std::mutex;
[[maybe_unused]] static void IOLockLock(IOLock *gate) { announce(FirstCall::mediaGate); gate->lock(); }
[[maybe_unused]] static void IOLockUnlock(IOLock *gate) { gate->unlock(); }
static unsigned mode = 2;
static std::atomic<bool> backendReady{true};
static unsigned native_ufs_store_mode() { return mode; }
static int native_ufs_store_sync() { announce(FirstCall::backend); return backendReady; }

struct BlockDevice {
    virtual IOReturn doSynchronizeCache() = 0;
    virtual IOReturn doSynchronize(UInt64, UInt64, IOOptionBits) = 0;
};

struct Media : BlockDevice {
    IOLock lock;
    IOLock *gate = &lock;
    bool online = true, directFailed = false;
#include "synchronize.inc"
};

struct PausedStore {
    std::promise<void> pageWritten, resume;
    bool bitmapOK;
    std::array<uint8_t, persist::kBlock> data{}, bitmap{};

    bool write(uint64_t block, uint32_t count, const void *bytes)
    {
        assert(count == 1);
        if (block == persist::pageBlock(1, 0)) {
            memcpy(data.data(), bytes, data.size());
            pageWritten.set_value();
            assert(resume.get_future().wait_for(5s) == std::future_status::ready);
            return true;
        }
        assert(block == 1);
        if (bitmapOK) memcpy(bitmap.data(), bytes, bitmap.size());
        return bitmapOK;
    }
};

static bool concurrent_flush(bool bitmapOK, bool barrier)
{
    Media media;
    PausedStore store;
    store.bitmapOK = bitmapOK;
    std::array<uint8_t, persist::kBlock> bits{}, data{};
    data.front() = 0x86;
    persist::Overlay overlay{};
    overlay.pages = 1;
    overlay.active = true;
    overlay.readOnly = false;
    overlay.bitmap = bits.data();
    auto writer = std::async(std::launch::async, [&] {
        std::lock_guard lock(media.lock);
        media.directFailed = !overlay.writePage(store, 0, data.data());
    });
    assert(store.pageWritten.get_future().wait_for(5s) == std::future_status::ready);
    assert(store.data == data && !store.bitmap[0]);
    std::promise<FirstCall> first;
    auto reached = first.get_future();
    auto flush = std::async(std::launch::async, [&] {
        firstCall = &first;
        return barrier ? media.doSynchronize(0, 8, 1) : media.doSynchronizeCache();
    });
    assert(reached.wait_for(5s) == std::future_status::ready);
    bool serialized = reached.get() == FirstCall::mediaGate;
    if (!serialized) {
        // Observe the previous driver's result before allowing its bitmap write.
        assert(flush.wait_for(5s) == std::future_status::ready);
    }
    store.resume.set_value();
    writer.get();
    auto result = flush.get();
    assert(store.bitmap[0] == (bitmapOK ? 1 : 0));
    return serialized && result == (bitmapOK ? kIOReturnSuccess : kIOReturnIOError);
}

int main()
{
    for (bool barrier : {false, true}) {
        for (bool bitmapOK : {true, false}) {
            if (!concurrent_flush(bitmapOK, barrier)) {
                std::puts("FAIL synchronization completed before the retained bitmap write or lost its error");
                return 1;
            }
        }
    }
    Media media;
    backendReady = false;
    assert(media.doSynchronizeCache() == kIOReturnIOError);
    mode = 1;
    assert(media.doSynchronizeCache() == kIOReturnSuccess);
    media.online = false;
    assert(media.doSynchronizeCache() == kIOReturnNotReady);
    media.gate = nullptr;
    assert(media.doSynchronizeCache() == kIOReturnNotReady);
    std::puts("PASS cache flush and range barrier serialize with bitmap commit and preserve errors");
}
