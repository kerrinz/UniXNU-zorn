#include "scheduler.inc"

struct IOMobileFramebuffer {
    std::mutex *fLock = &writerLock;
    ZornPresentWake384::Event fZornWriterProgress395;
    void signalWriterProgress395();
    void unlockExternalWriter395();
    void waitForWriterProgress395(uint64_t observed);
};

#include "writer-functions.inc"

int main()
{
    IOMobileFramebuffer fb;
    const auto initial = fb.fZornWriterProgress395.snapshot();
    fb.waitForWriterProgress395(initial);
    assert(queue.arms == 1 && queue.timeouts == 1 && !queue.wakes);

    auto releaseWriter = [&] {
        writerLock.lock();
        fb.unlockExternalWriter395();
    };

    // A release between refusal and arming must skip the old fixed sleep.
    reset();
    releaseWriter();
    assert(fb.fZornWriterProgress395.snapshot() == initial + 1);
    fb.waitForWriterProgress395(initial);
    assert(!queue.arms && !queue.blocks);

    reset();
    duringArm = releaseWriter;
    fb.waitForWriterProgress395(initial + 1);
    assert(queue.arms == 1 && queue.cancels == 1 && !queue.blocks && !queue.wakes);

    reset();
    beforeBlock = releaseWriter;
    fb.waitForWriterProgress395(initial + 2);
    assert(queue.wakes == 1 && queue.blocks == 1 && !queue.timeouts);

    reset();
    queue.defer = true;
    writerLock.lock();
    std::thread waiter([&] { fb.waitForWriterProgress395(initial + 3); });
    {
        std::unique_lock lock(queue.mutex);
        queue.changed.wait(lock, [] { return queue.enteredBlock; });
    }
    // Scheduler asserts the actual writer unlock precedes thread_wakeup.
    fb.unlockExternalWriter395();
    waiter.join();
    assert(queue.wakes == 1 && !queue.timeouts && !queue.cancels);

    reset();
    fb.signalWriterProgress395(); // The reservation expired before taking fLock.
    fb.waitForWriterProgress395(initial + 4);
    assert(!queue.arms && !queue.blocks);

    reset();
    rejectArm = true;
    fb.waitForWriterProgress395(initial + 5);
    assert(queue.arms == 1 && !queue.blocks && !queue.cancels);
}
