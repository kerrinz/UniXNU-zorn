// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornTouchHost26.h"
#include "ZornTouchPacing.h"

OSDefineMetaClassAndStructors(ZornTouchHost26, OSObject);

IOReturn ZornTouchHost26::create(IOService &actualProvider,
    OSObject &actualBusStorage, ZornTouchIdBus &actualBus,
    ZornTouchHost26 *&output)
{
    if (output) return kIOReturnBadArgument;
    auto *host = new ZornTouchHost26;
    if (!host) return kIOReturnNoMemory;
    if (!host->init()) { host->release(); return kIOReturnError; }
    host->lock_ = IOLockAlloc();
    output = host;
    if (!host->lock_) return kIOReturnNoMemory;
    host->retain(); // pin before borrowing any actual board/resource reference
    actualProvider.retain();
    actualBusStorage.retain();
    host->provider_ = &actualProvider;
    host->busStorage_ = &actualBusStorage;
    host->bus_ = &actualBus;
    host->status_.phase = Phase::Created;
    return kIOReturnSuccess;
}

void ZornTouchHost26::phase(Phase value)
{
    IOLockLock(lock_);
    status_.phase = value;
    IOLockUnlock(lock_);
}

bool ZornTouchHost26::requestedStop()
{
    IOLockLock(lock_);
    const bool stop = status_.stopRequested;
    if (stop) status_.phase = Phase::RequestedStop;
    IOLockUnlock(lock_);
    return stop;
}

ZornTouchHost26::Status ZornTouchHost26::start(unsigned pacingMode,uint32_t frameReadLimit)
{return startMode(pacingMode,{false,frameReadLimit});}
ZornTouchHost26::Status ZornTouchHost26::startContinuous(unsigned pacingMode)
{return startMode(pacingMode,{true,0});}
ZornTouchHost26::Status ZornTouchHost26::startMode(unsigned pacingMode,ZornTouchRunPolicy26 policy)
{
    if (!lock_ || !provider_ || !busStorage_ || !bus_) return readStatus();
    ZornTouchPacing::Settings pacing;
    IOLockLock(lock_);
    if (status_.attempted || status_.stopRequested) {
        IOLockUnlock(lock_); return readStatus();
    }
    status_.attempted = true;
    if (!policy.valid() || !ZornTouchPacing::select(pacingMode, pacing)) {
        status_.phase = Phase::RejectedArguments;
        IOLockUnlock(lock_); return readStatus();
    }
    // Exclusive caller-owned bus. Same pacing is consumed during calibration
    // and acquisition; no bootarg/default mode is chosen by this private host.
    bus_->cooperateEvery = pacing.cooperateBytes;
    IOLockUnlock(lock_);

    if (requestedStop()) return readStatus();
    phase(Phase::ServiceAllocate);
    auto *service = new ZornTouchEventService26;
    IOLockLock(lock_);
    service_ = service;
    status_.serviceAllocated = service != nullptr;
    IOLockUnlock(lock_);
    if (!service) return readStatus();
    phase(Phase::ServiceInit);
    const bool initialized = service->init();
    IOLockLock(lock_);
    status_.initialized = initialized;
    status_.initReturned = true;
    IOLockUnlock(lock_);
    if (!initialized || requestedStop()) return readStatus();

    phase(Phase::WorkerConstruct);
    ZornFt3683Worker26 *worker = nullptr;
    const IOReturn construction = ZornFt3683Worker26::create(
        *busStorage_, *bus_, *service, worker);
    IOLockLock(lock_);
    worker_ = worker;
    status_.workerConstructStatus = construction;
    status_.workerConstructReturned = true;
    const bool alreadyRequested = status_.stopRequested;
    IOLockUnlock(lock_);
    if (construction) return readStatus();
    if (alreadyRequested) worker->requestStop();
    if (requestedStop()) return readStatus();
    phase(Phase::Baseline);
    // Preserve the retained runtime's order: genuine >=4 calibration samples
    // before any service attach/start/register. No synthetic calibration frame.
    worker->calibrateBeforeServiceStart();
    if (worker->readStatus().phase != ZornFt3683Worker26::Phase::BaselineReady ||
        requestedStop()) return readStatus();

    phase(Phase::ServiceAttach);
    const bool attached = service->attach(provider_);
    IOLockLock(lock_);
    status_.attached = attached;
    status_.attachReturned = true;
    IOLockUnlock(lock_);
    if (!attached || requestedStop()) return readStatus();
    phase(Phase::ServiceStart);
    const bool started = service->start(provider_);
    IOLockLock(lock_);
    status_.started = started;
    status_.startReturned = true;
    IOLockUnlock(lock_);
    if (!started || requestedStop()) return readStatus();
    worker->markServiceStarted();

    phase(Phase::ServiceRegister);
    service->setName("ZornFT3683Touch");
    service->registerService(); // original default asynchronous registration
    IOLockLock(lock_);
    status_.registerCallReturned = true;
    IOLockUnlock(lock_);
    if (requestedStop()) return readStatus();
    phase(Phase::ThreadAttempt);
    const IOReturn admission = policy.continuous ? worker->startContinuous(pacingMode) : worker->start(pacingMode,policy.limit);
    IOLockLock(lock_);
    status_.threadAdmissionStatus = admission;
    status_.threadAdmissionReturned = true;
    IOLockUnlock(lock_);
    return readStatus();
}

ZornTouchHost26::Status ZornTouchHost26::readStatus()
{
    if (!lock_) return status_;
    IOLockLock(lock_);
    Status result = status_;
    auto *worker = worker_;
    IOLockUnlock(lock_);
    // All borrows are permanently retained. Do not hold the host gate while
    // entering a second object's gate or a service/workloop callback.
    if (worker) {
        result.worker = worker->readStatus();
        result.workerStatusValid = true;
    }
    return result;
}

void ZornTouchHost26::requestStop()
{
    if (!lock_) return;
    IOLockLock(lock_);
    status_.stopRequested = true;
    auto *worker = worker_;
    IOLockUnlock(lock_);
    if (worker) worker->requestStop();
}

void ZornTouchHost26::free()
{
    // Successful construction pins lifetime before refs/partial startup. Only
    // an unpinned construction failure reaches free; no inferred teardown.
    if (lock_) { IOLockFree(lock_); lock_ = nullptr; }
    OSObject::free();
}
