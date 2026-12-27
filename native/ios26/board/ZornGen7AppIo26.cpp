#include "ZornBenchScan26.h"
#include <kern/thread.h>
#include "ZornHandover26.h"
extern "C" uint32_t zorn_bench_epoch;
#include "ZornScanLease26.h"
extern "C" void zorn26_submit_failure(unsigned, unsigned, unsigned);
extern "C" volatile uint32_t zorn_s6_last[10];
extern "C" void zorn_mpss_log_line(const char *line);
static volatile uint32_t zorn_s6_logs = 0;
extern "C" volatile unsigned int zorn_direct_wc_enabled;
#include "ZornProgressGate203.h"
#include "ZornClientTrace240.h"
// SPDX-License-Identifier: MIT
#include "ZornGen7AppIo26.h"
#include "ZornClientFailureStore261.h"
#include "ZornGen7HostRing26.h"
#include "ZornGen7TaskAdmission26.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <kern/clock.h>
#include <kern/task_ref.h>
#include <kern/sched_prim.h>
#include <os/cpp_util.h>
#include <string.h>
#include <sys/proc.h>
#include <sys/proc_private.h>
#include "ZornApplicationObservation26.h"
#include "ZornApplicationObservation26.inc"
#include "ZornDesktopIdentity271.h"
static ZornDesktopIdentity271 desktopIdentity271;
extern "C" int zorn26_desktop_identity271(uint64_t *unique,uint32_t *pid){return unique&&pid&&desktopIdentity271.snapshot(*unique,*pid);}
OSDefineMetaClassAndStructors(ZornGen7AppIoService26,IOAcceleratorES)
OSDefineMetaClassAndStructors(ZornGen7AppIoClient26,IOUserClient)
// Only scalar atomics in resident kernel storage; no object access in snapshot.
static uint32_t zornClientEvents240;
struct ZornClientPace26 {
    uintptr_t client;
    uint32_t lastFence;
    uint32_t lastCompFence;
    uint32_t flags;
    uint64_t lastSubmitTime;
};
static ZornClientPace26 gZornClientPace26[64]{};
static uintptr_t gZornCompositorClient26 = 0;
static uint32_t gZornCompositorFence26 = 0;
static uint64_t gZornCompositorTime26 = 0;
static bool zorn26_is_poster_proc(const char *s) {
    if (!s) return false;
    for (; *s; ++s) if (strncmp(s, "Poster", 6) == 0) return true;
    return false;
}
static void zorn26_pace_register(uintptr_t c, bool isCompositor, bool isPoster) {
    if (isCompositor) __atomic_store_n(&gZornCompositorClient26, c, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 64u; ++i) {
        uintptr_t cur = __atomic_load_n(&gZornClientPace26[i].client, __ATOMIC_ACQUIRE);
        if (cur == c) {
            __atomic_store_n(&gZornClientPace26[i].lastFence, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].lastCompFence, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].flags, isPoster ? 1u : 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].lastSubmitTime, 0ULL, __ATOMIC_RELEASE);
            return;
        }
        if (cur == 0 && __atomic_compare_exchange_n(&gZornClientPace26[i].client, &cur, c, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&gZornClientPace26[i].lastFence, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].lastCompFence, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].flags, isPoster ? 1u : 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].lastSubmitTime, 0ULL, __ATOMIC_RELEASE);
            return;
        }
    }
}
static void zorn26_pace_wait_poster(uintptr_t c) {
    if (!c || c == __atomic_load_n(&gZornCompositorClient26, __ATOMIC_ACQUIRE)) return;
    unsigned slot = 64u;
    for (unsigned i = 0; i < 64u; ++i) {
        if (__atomic_load_n(&gZornClientPace26[i].client, __ATOMIC_ACQUIRE) == c) {
            slot = i;
            break;
        }
    }
    if (slot >= 64u || !(__atomic_load_n(&gZornClientPace26[slot].flags, __ATOMIC_ACQUIRE) & 1u)) return;
    const uint64_t compAt = __atomic_load_n(&gZornCompositorTime26, __ATOMIC_ACQUIRE);
    const uint64_t now = mach_absolute_time();
    uint64_t activeWin = 0;
    nanoseconds_to_absolutetime(30000000ULL, &activeWin);
    if (!compAt || now < compAt || now - compAt > activeWin) return;
    uint64_t minInterval = 0;
    nanoseconds_to_absolutetime(33000000ULL, &minInterval);
    const uint64_t lastSub = __atomic_load_n(&gZornClientPace26[slot].lastSubmitTime, __ATOMIC_ACQUIRE);
    if (lastSub && now >= lastSub && now - lastSub < minInterval) {
        if (assert_wait_deadline((event_t)&gZornClientPace26[slot], THREAD_UNINT, lastSub + minInterval) == THREAD_WAITING)
            thread_block(THREAD_CONTINUE_NULL);
    }
    const uint32_t compFence = __atomic_load_n(&gZornCompositorFence26, __ATOMIC_ACQUIRE);
    const uint32_t ownComp = __atomic_load_n(&gZornClientPace26[slot].lastCompFence, __ATOMIC_ACQUIRE);
    if (!compFence || ownComp != compFence) return;
    uint64_t deadline = 0;
    clock_interval_to_deadline(12, kMillisecondScale, &deadline);
    if (assert_wait_deadline((event_t)&gZornCompositorFence26, THREAD_UNINT, deadline) == THREAD_WAITING) {
        if (__atomic_load_n(&gZornCompositorFence26, __ATOMIC_ACQUIRE) != compFence)
            clear_wait(current_thread(), THREAD_AWAKENED);
        else
            thread_block(THREAD_CONTINUE_NULL);
    }
}
static uint32_t zorn26_pace_target(uintptr_t c) {
    if (!c || c == __atomic_load_n(&gZornCompositorClient26, __ATOMIC_ACQUIRE)) return 0u;
    for (unsigned i = 0; i < 64u; ++i) {
        if (__atomic_load_n(&gZornClientPace26[i].client, __ATOMIC_ACQUIRE) == c) {
            const uint32_t own = __atomic_load_n(&gZornClientPace26[i].lastFence, __ATOMIC_ACQUIRE);
            if (__atomic_load_n(&gZornClientPace26[i].flags, __ATOMIC_ACQUIRE) & 1u) {
                const uint32_t comp = __atomic_load_n(&gZornCompositorFence26, __ATOMIC_ACQUIRE);
                return comp > own ? comp : own;
            }
            return own;
        }
    }
    return 0u;
}
static void zorn26_pace_record(uintptr_t c, uint32_t fence) {
    if (!c || !fence) return;
    const uint64_t now = mach_absolute_time();
    if (c == __atomic_load_n(&gZornCompositorClient26, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&gZornCompositorTime26, now, __ATOMIC_RELEASE);
        __atomic_store_n(&gZornCompositorFence26, fence, __ATOMIC_RELEASE);
        thread_wakeup((event_t)&gZornCompositorFence26);
    }
    const uint32_t compNow = __atomic_load_n(&gZornCompositorFence26, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < 64u; ++i) {
        if (__atomic_load_n(&gZornClientPace26[i].client, __ATOMIC_ACQUIRE) == c) {
            __atomic_store_n(&gZornClientPace26[i].lastFence, fence, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].lastCompFence, compNow, __ATOMIC_RELEASE);
            __atomic_store_n(&gZornClientPace26[i].lastSubmitTime, now, __ATOMIC_RELEASE);
            return;
        }
    }
}

// BEGIN_FAILURE261: exported source-owned diagnostic backend,not a GPU provider.
static ZornClientFailureStore261 zornFailure261;
extern "C" uint64_t zorn_failure_bind261(uintptr_t client,uint64_t unique,uint32_t pid){return zornFailure261.bind(client,unique,pid);}
extern "C" int zorn_failure_begin261(uintptr_t client,uint64_t token,uint32_t method,unsigned closing){return zornFailure261.begin(client,token,reinterpret_cast<uintptr_t>(current_thread()),method,closing!=0);}
extern "C" void zorn_failure_end261(uint64_t token){zornFailure261.end(token,reinterpret_cast<uintptr_t>(current_thread()));}
extern "C" void zorn_failure_note261(uint32_t stage,uint32_t raw,uint32_t kind,uint32_t reason,uint32_t a,uint32_t b){zornFailure261.noteThread(reinterpret_cast<uintptr_t>(current_thread()),stage,raw,kind,reason,a,b);}
extern "C" void zorn_failure_client261(uintptr_t client,uint64_t token,uint32_t stage,uint32_t raw,uint32_t kind,uint32_t reason,uint32_t a,uint32_t b){zornFailure261.noteClient(client,token,stage,raw,kind,reason,a,b);}
extern "C" void zorn_failure_finish261(uint64_t token,uint32_t raw){zornFailure261.finish(token,raw);}
extern "C" int zorn_failure_snapshot261(uint32_t frame,ZornClientFailure261*out){return out&&zornFailure261.snapshot(frame,*out);}
extern "C" void zorn_failure_target_begin261(uint64_t token,ZornClientFailureScope261*out){if(out)zornFailure261.targetBegin(token,reinterpret_cast<uintptr_t>(current_thread()),*out);}
extern "C" void zorn_failure_target_end261(const ZornClientFailureScope261*saved){if(saved)zornFailure261.targetEnd(reinterpret_cast<uintptr_t>(current_thread()),*saved);}
// END_FAILURE261

extern "C" void zorn26_client_event240(unsigned event) {
    if(event<ZornClientTraceEvents240)
        __atomic_fetch_or(&zornClientEvents240,1u<<event,__ATOMIC_RELAXED);
}
// Called by the actual application-close entry, before any Close callouts.
// Preserve discovery milestones; the upper four bits describe this close.
extern "C" void zorn26_client_close_reset242(void) {
    __atomic_fetch_and(&zornClientEvents240,0xfffffu,__ATOMIC_RELAXED);
}
extern "C" uint32_t zorn26_client_snapshot240(void) {
    return __atomic_load_n(&zornClientEvents240,__ATOMIC_RELAXED);
}
static_assert(__is_same(decltype(((IOUserClient*)nullptr)->removeMappingForDescriptor(nullptr)),IOMemoryMap*));
IOReturn ZornGen7AppIoService26::createAndPublish(ZornGen7HostRing26 &owner,OSObject &authorityOwner,const ZornGen7AppAuthority26 &authority,IOService *&out)
{
    if(out || !authority.acquire || !authority.check || !authority.release)return kIOReturnBadArgument;auto *platform=IOService::getPlatform();if(!platform)return kIOReturnNotReady;
    // Same actual publisher thread; bounded diagnostics add no service/client authority.
    if(!zorn26_gpu_diagnostic_gate203(3))return kIOReturnTimeout;
    auto *p=new ZornGen7AppIoService26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}
    p->clients_=IOLockAlloc();if(!p->clients_){p->release();return kIOReturnNoMemory;}owner.retain();p->owner_=&owner;authorityOwner.retain();p->authorityOwner_=&authorityOwner;p->authority_=authority;
    // Retain every partial after attachment has been attempted.
    out=p;
    // These are the two actual keys consumed by Metal's existing discovery.
    // They select the independently built K80 plugin only;no user-client
    // grant,IGPU type1 success,Apple hardware model or capability is invented.
#if !defined(ZORN_GEN7_APP_PROBE186)
    if(!p->setProperty("MetalPluginName","NativeAdrenoMetal") ||
       !p->setProperty("MetalPluginClassName","NativeAdrenoMetalDevice"))return kIOReturnNoMemory;
#endif
    // The qualification build discovers this exact class directly. Its retained
    // old root Metal plugin must not automatically claim this exclusive client.
    // Normal Metal builds retain the existing discovery properties above.
    if(!zorn26_gpu_diagnostic_gate203(4))return kIOReturnTimeout;
    if(!p->attach(platform) || !p->start(platform))return kIOReturnNotReady;
    p->setName("ZornGen7DirectApplicationIo");
    if(!zorn26_gpu_diagnostic_gate203(5))return kIOReturnTimeout;
    zorn26_client_event240(0);
    p->registerService();
    zorn26_client_event240(1);
    if(!zorn26_gpu_diagnostic_gate203(6))return kIOReturnTimeout;
    return kIOReturnSuccess;
}
IOReturn ZornGen7AppIoService26::setProperties(OSObject *)
{return kIOReturnUnsupported;} // normal preexisting app-service mutation refusal
void ZornGen7AppIoService26::free(){if(clients_)IOLockFree(clients_);clients_=nullptr;if(authorityOwner_)authorityOwner_->release();authorityOwner_=nullptr;if(owner_)owner_->release();owner_=nullptr;IOService::free();}
IOReturn ZornGen7AppIoService26::newUserClient(task_t task,void *security,UInt32 type,OSDictionary *properties,IOUserClient **out)
{
    zorn26_client_event240(2);
    if(out)*out=nullptr;if(!out || !owner_)return kIOReturnBadArgument;
    // Distinct application endpoint;normal XNU entitlement/MACF/filter and
    // registerOwner admission completes before any GPU acquisition. Native
    // initialization is deferred to the first actual method on this client.
    if(!task || task==kernel_task || task!=current_task() || type!=0x4147)return kIOReturnNotPermitted;
    zorn26_client_event240(3);
    const auto serviceAdmission=ZornGen7AdmitTaskService26(*this,task,type);
    zorn26_client_event240(4);
    if(serviceAdmission)return serviceAdmission; // no GPU attempt and no consumed session
    if(!clients_)return kIOReturnNotReady;
    // Each admitted IOKit connection owns metadata only until its first method.
    // Do not acquire native resources for an unused connection.
    zorn26_client_event240(5);
    auto *p=new ZornGen7AppIoClient26;if(!p)return kIOReturnNoMemory;
    zorn26_client_event240(6);
    if(!p->initWithTask(task,security,type,properties)){p->release();return kIOReturnNoMemory;}
    zorn26_client_event240(7);
    retain();p->service_=this;
    task_reference(task);p->openingTask_=task;
    p->serial_=IOLockAlloc();p->views_=IONewZero(ZornGen7AppIoClient26::View,ZornGen7AppIoClient26::ViewCount);
    if(!p->serial_ || !p->views_){p->release();return kIOReturnNoMemory;}
    owner_->retain();p->owner_=owner_;authorityOwner_->retain();p->authorityOwner_=authorityOwner_;p->authority_=authority_;
    // No native acquisition yet:normal IOKit failure may free this object.
    zorn26_client_event240(8);
    if(!p->attach(this)){p->release();return kIOReturnNotReady;}
    zorn26_client_event240(9);
    if(!p->start(this)){p->detach(this);p->release();return kIOReturnNotReady;}
    zorn26_client_event240(10);
    const auto clientAdmission=ZornGen7AdmitTaskClient26(*p,p->openingTask_,type);
    zorn26_client_event240(11);
    if(clientAdmission){
        // No GPU session/table/BO has been created. This unpublished client
        // has only normal IOKit metadata/task/filter references to unwind.
        p->stop(this);p->detach(this);p->release();
        return clientAdmission;
    }
    zorn26_client_event240(12);
    p->live_=true;*out=p;
    zorn26_client_event240(13);
    return kIOReturnSuccess;
    // No actual GPU/native operation here. A mandatory real authority provider
    // is retained,not manufactured;this candidate is not yet published/bound.
}
IOReturn ZornGen7AppIoService26::reserveNativeClient(ZornGen7AppIoClient26 &actual)
{
    // Called under this admitted client's serial lock,before attempted_/pinning.
    // Refusal creates no native authority,OOB,VM or BO state and may close normally.
    if(!clients_ || !owner_ || !actual.serial_ || !actual.views_ || actual.viewError_ ||
       actual.service_!=this || actual.getProvider()!=this ||
       actual.owner_!=owner_ || !actual.live_ || actual.closing_ || actual.attempted_ ||
       !actual.openingTask_ || actual.openingTask_==kernel_task ||
       actual.openingTask_!=current_task())return kIOReturnNotReady;
    IOLockLock(clients_);
    unsigned count=0;
    for(auto *p=client_;p;p=p->nativeNext_){
        if(p==&actual || ++count>=64){IOLockUnlock(clients_);return kIOReturnExclusiveAccess;}}
    if(actual.nativeNext_){IOLockUnlock(clients_);return kIOReturnNotReady;}
    actual.nativeNext_=client_;client_=&actual;reserved_=true;
    IOLockUnlock(clients_);return kIOReturnSuccess;
}
void ZornGen7AppIoService26::returnClientSlot(ZornGen7AppIoClient26 *actual)
{
    if(!clients_)return;IOLockLock(clients_);
    auto **slot=&client_;
    while(*slot && *slot!=actual)slot=&(*slot)->nativeNext_;
    if(*slot){*slot=actual->nativeNext_;actual->nativeNext_=nullptr;}
    reserved_=client_!=nullptr;
    IOLockUnlock(clients_);
    // Software slot only. Caller must have either attempted no native work,
    // or completed actual process/OOB/authority close successfully.
}
bool ZornGen7AppIoClient26::matchesOwnedSession(const ZornGen7HostRing26 &ring,const IOService *service,
    task_t task,bool closing) const
{
    return owner_==&ring && service_ && service_==service && getProvider()==service_ &&
        openingTask_==task && task && task!=kernel_task && live_ && attempted_ && pinned_ &&
        serial_ && views_ && !viewError_ && (closing?
        (closing_ && closingThread_==current_thread() && closingThread_!=THREAD_NULL):!closing_);
    // Called only by the retained actual Ring inside this serialized client's
    // method/close. Kernel task may close only this exact ongoing clientClose.
}
IOReturn ZornGen7AppIoClient26::ensureProcess()
{
    // Caller holds serial_;there is no acquire retry or failed partial cleanup.
    zorn26_client_event240(14);
    if(attempted_)return attemptRaw_;
    if(!service_)return kIOReturnNotReady;
    const auto reserved=service_->reserveNativeClient(*this);
    if(reserved)return reserved; // no attempted flag,pin or permanent native failure
    retain();pinned_=true;attempted_=true; // keep actual partials from the first authority call onward
    // Observation follows real hardware sessions,not independent unused metadata.
    if(auto process=static_cast<proc_t>(get_bsdtask_info(openingTask_))){
        desktopIdentity271.observe(proc_best_name(process),proc_uniqueid(process),uint32_t(proc_pid(process)));
        appObservationBind(reinterpret_cast<uintptr_t>(this),proc_uniqueid(process),uint32_t(proc_pid(process)));
        const char *_zornPname = proc_best_name(process);
        zorn26_pace_register(reinterpret_cast<uintptr_t>(this),
            _zornPname && strcmp(_zornPname, "backboardd") == 0,
            zorn26_is_poster_proc(_zornPname));
    }
    zorn26_client_event240(15);
    attemptRaw_=owner_->prepareApplicationExecution(*this,openingTask_,0x4147,*authorityOwner_,authority_,execution_);
    zorn26_client_event240(16);
    if(attemptRaw_==kIOReturnBusy && !execution_){
        // The exact Ring refused before createApplicationExecution; actual
        // AppExecution publishes every partial before its first foreign call.
        // Only these unused CPU metadata references are returned. This does
        // not retry an acquisition or unwind any attempted Board/OOB/VM work.
        attempted_=false;pinned_=false;service_->returnClientSlot(this);release();
        return attemptRaw_;
    }
    // Only the actual native reservation/partial receives a diagnostic token.
    // Healthy unattempted Busy above has already returned its unused CPU slot.
    if(auto process=static_cast<proc_t>(get_bsdtask_info(openingTask_)))
        failureToken261_=zorn_failure_bind261(reinterpret_cast<uintptr_t>(this),proc_uniqueid(process),uint32_t(proc_pid(process)));
    if(!attemptRaw_)appObservationEvent(reinterpret_cast<uintptr_t>(this),2,0,0);
    if(!attemptRaw_)attemptRaw_=owner_->acquireApplicationOob(*this,*execution_);
    if(!attemptRaw_)appObservationEvent(reinterpret_cast<uintptr_t>(this),4,0,0);
    if(!attemptRaw_)attemptRaw_=owner_->openApplicationProcess(*this,*execution_,process_);
    appObservationEvent(reinterpret_cast<uintptr_t>(this),attemptRaw_?0:8,0,uint32_t(attemptRaw_));
    return attemptRaw_;
}
IOReturn ZornGen7AppIoClient26::dropViews(uint32_t token)
{
    if(viewError_)return viewError_;if(token>ViewCount)return kIOReturnBadArgument;
    for(size_t i=0;i<ViewCount;++i){auto &v=views_[i];if(!v.descriptor || (token && token!=i+1))continue;
        while(auto *mapping=removeMappingForDescriptor(v.descriptor)){
            const auto raw=mapping->unmap();if(raw){v.quarantine=mapping;viewError_=raw;return raw;}mapping->release();
        }
        v.descriptor->release();v.descriptor=nullptr;
    }
    return kIOReturnSuccess;
}
IOReturn ZornGen7AppIoClient26::run(uint32_t method,const void *input,size_t inputBytes,void *output,size_t outputBytes)
{

    const auto submitTime = []() -> uint64_t {
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns / 1000;
    };
    const auto submitTid = (method == NativeAdrenoMethodSubmit || method == NativeAdrenoMethodSubmitBatch)
        ? thread_tid(current_thread()) : 0ULL;
    const auto notifyAtEntry = submitTid ? __atomic_load_n(&zornBenchScan26.lastNotify, __ATOMIC_ACQUIRE) : 0;
    ZornSubmitPath26::Scope path(zornBenchScan26.paths, submitTid, submitTid ? submitTime() : 0);
    if (path.owned) path.owned->stamp.notify = notifyAtEntry;
    zorn26_client_event240(17);
    if(!serial_)return kIOReturnNotReady;
    if (owner_ && (method == NativeAdrenoMethodSubmit || method == NativeAdrenoMethodSubmitBatch)) {
        zorn26_pace_wait_poster(reinterpret_cast<uintptr_t>(this));
        const uint32_t paceFence = zorn26_pace_target(reinterpret_cast<uintptr_t>(this));
        if (paceFence) (void)owner_->awaitApplicationFenceIrq299(paceFence, 50000000ULL);
    }
    NativeAdrenoAbiWaitFence adjustedWait299{};
    if(method==NativeAdrenoMethodWaitFence && input && inputBytes==sizeof(NativeAdrenoAbiWaitFence) &&
       !outputBytes && owner_){
        memcpy(&adjustedWait299,input,sizeof(adjustedWait299));
        if(adjustedWait299.timeout_ns)
            adjustedWait299.timeout_ns=owner_->awaitApplicationFenceIrq299(adjustedWait299.fence,adjustedWait299.timeout_ns);
        input=&adjustedWait299;
    }else if((method==NativeAdrenoMethodBoMap || method==NativeAdrenoMethodBoFree) && owner_){
        owner_->awaitApplicationLatestFenceIrq303(1000000000ull);
    }
    if (path.owned) path.owned->stamp.request = submitTime();
    IOLockLock(serial_);bool tracing261=false;
    if (path.owned) path.owned->stamp.locked = submitTime();
    auto done=[&](IOReturn raw){
        if (raw && submitTid) {
            const auto *t = path.owned ? &path.owned->stamp : nullptr;
            const unsigned stage = !t ? 0 : t->dispatch ? 5 : t->restored ? 4 :
                t->selecting ? 3 : t->gateHeld ? 2 : 1;
            zorn26_submit_failure(method, uint32_t(raw), stage);
        }
        if(tracing261){if(raw)zorn_failure_note261(ZornFailureRun261,uint32_t(raw),
            raw==kIOReturnBusy||raw==kIOReturnTimeout?ZornFailurePending261:
            raw==kIOReturnBadArgument||raw==kIOReturnUnsupported||raw==kIOReturnNotPermitted?ZornFailureReject261:ZornFailureBackend261,
            ZornFailureGeneric261,method,0);zorn_failure_end261(failureToken261_);}
        appObservationEvent(reinterpret_cast<uintptr_t>(this),0,method,uint32_t(raw));IOLockUnlock(serial_);return raw;};
    if(!live_ || closing_ || viewError_ || !owner_ || !openingTask_)return done(kIOReturnNotReady);
    if(current_task()!=openingTask_)return done(kIOReturnNotPermitted);
    const auto prepared=ensureProcess();
    tracing261=zorn_failure_begin261(reinterpret_cast<uintptr_t>(this),failureToken261_,method,0)!=0;
    if(prepared){if(tracing261)zorn_failure_note261(ZornFailurePrepare261,uint32_t(prepared),ZornFailureBackend261,ZornFailureState261,method,0);return done(prepared);}
    if(method==NativeAdrenoMethodBoCpuUnmap && input && inputBytes==sizeof(NativeAdrenoAbiBoCpuUnmap)){
        NativeAdrenoAbiBoCpuUnmap request{};memcpy(&request,input,sizeof(request));uint32_t leases=0;
        auto raw=owner_->applicationIoLeases(*this,*execution_,*process_,request,leases);if(raw)return done(raw);
        if(leases<=1){raw=dropViews(request.token);if(raw)return done(raw);}
    }
    IOReturn dispatchRaw = owner_->dispatchApplicationProcess(*this,*execution_,*process_,method,input,inputBytes,output,outputBytes);
    // Only this private pre-submit result guarantees no IB was published.
    // Bound additional attempts by time as well as by the number of swaps.
    ZornScanLease26::WriterWait writerWait;
    uint64_t retryDeadline = 0;
    bool posterRetry = false;
    if (dispatchRaw == static_cast<IOReturn>(ZornScanLease26::kRetryWait)) {
        const char *name = proc_best_name(current_proc());
        posterRetry = name && strncmp(name, "MercuryPoster", 13) == 0;
        clock_interval_to_deadline(posterRetry ? 240 : 90, kMillisecondScale, &retryDeadline);
    }
    for (unsigned scanRetry = 0; dispatchRaw == static_cast<IOReturn>(ZornScanLease26::kRetryWait) &&
         scanRetry < (posterRetry ? 32u : 6u) && (scanRetry < 2 || mach_absolute_time() < retryDeadline); ++scanRetry) {
        if (tracing261) { zorn_failure_end261(failureToken261_); tracing261 = false; }
        IOLockUnlock(serial_);
        if (posterRetry || scanRetry >= 2) writerWait.begin();
        // An enqueued frame can precede the swap sequence increment.
        // Yield instead of exhausting all attempts while the presenter runs.
        if (posterRetry && scanRetry && !zorn26_swap_in_flight()) IOSleep(1);
        zorn26_wait_scan_ready();
        IOLockLock(serial_);
        if (!live_ || closing_ || viewError_ || !owner_ || !openingTask_) return done(kIOReturnNotReady);
        if (current_task() != openingTask_) return done(kIOReturnNotPermitted);
        tracing261 = zorn_failure_begin261(reinterpret_cast<uintptr_t>(this), failureToken261_, method, 0) != 0;
        dispatchRaw = owner_->dispatchApplicationProcess(*this,*execution_,*process_,method,input,inputBytes,output,outputBytes);
    }
    if (dispatchRaw == static_cast<IOReturn>(ZornScanLease26::kRetryWait)) {
        zorn26_submit_failure(method, uint32_t(kIOReturnBusy), 6);
        {
            const uint32_t sn = __atomic_fetch_add(&zorn_s6_logs, 1u, __ATOMIC_RELAXED);
            if (sn < 24u) {
                const char *pn = proc_best_name(current_proc());
                char line[216];
                snprintf(line, sizeof(line),
                         "K80 S6 #%u proc=%s p=%u wr=%u unm=%u wc=%u ov=%u gen=%u sh=%u pd=%u q=%x fl=%u",
                         sn + 1u, pn ? pn : "?",
                         __atomic_load_n(&zorn_s6_last[0], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[1], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[2], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[3], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[4], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[5], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[6], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[7], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[8], __ATOMIC_RELAXED),
                         __atomic_load_n(&zorn_s6_last[9], __ATOMIC_RELAXED));
                zorn_mpss_log_line(line);
            }
        }
        dispatchRaw = kIOReturnBusy;
    }
    if (!dispatchRaw && output && outputBytes >= sizeof(NativeAdrenoAbiSubmitReply) &&
        (method == NativeAdrenoMethodSubmit || method == NativeAdrenoMethodSubmitBatch)) {
        zorn26_pace_record(reinterpret_cast<uintptr_t>(this),
            uint32_t(static_cast<const NativeAdrenoAbiSubmitReply *>(output)->fence));
    }
    return done(dispatchRaw);
}
IOReturn ZornGen7AppIoClient26::action(OSObject *object,void *,IOExternalMethodArguments *args)
{
    zorn26_client_event240(18);
    auto *p=OSDynamicCast(ZornGen7AppIoClient26,object);if(!p || !args)return kIOReturnBadArgument;
    const auto raw=p->run(args->selector,args->structureInput,args->structureInputSize,args->structureOutput,args->structureOutputSize);
    zorn26_application_native_return225(reinterpret_cast<uintptr_t>(p),reinterpret_cast<uintptr_t>(args),args->selector,2,uint32_t(raw));
    return raw;
}
IOReturn ZornGen7AppIoClient26::externalMethod(uint32_t selector,IOExternalMethodArguments *args,IOExternalMethodDispatch *,OSObject *,void *)
{
    zorn26_client_event240(19);
    static const IOExternalMethodDispatch table[]={
        {action,0,0,0,sizeof(NativeAdrenoAbiParams)},
        {action,0,sizeof(NativeAdrenoAbiBoAlloc),0,sizeof(NativeAdrenoAbiBoAllocReply)},
        {action,0,sizeof(NativeAdrenoAbiBoMap),0,sizeof(NativeAdrenoAbiBoMapReply)},
        {action,0,sizeof(NativeAdrenoAbiBoFree),0,0},
        {action,0,sizeof(NativeAdrenoAbiSubmit),0,sizeof(NativeAdrenoAbiSubmitReply)},
        {action,0,sizeof(NativeAdrenoAbiWaitFence),0,0},
        {action,0,0,0,sizeof(NativeAdrenoAbiTimestamp)},
        {action,0,0,0,sizeof(NativeAdrenoAbiStatus)},
        {action,0,sizeof(NativeAdrenoAbiMetadata),0,0},
        {action,0,sizeof(NativeAdrenoAbiMetadata),0,sizeof(NativeAdrenoAbiMetadata)},
        {action,0,sizeof(NativeAdrenoAbiQueue),0,sizeof(NativeAdrenoAbiQueueReply)},
        {action,0,sizeof(NativeAdrenoAbiQueue),0,0},
        {action,0,sizeof(NativeAdrenoAbiBoCpuMap),0,sizeof(NativeAdrenoAbiBoCpuMapReply)},
        {action,0,sizeof(NativeAdrenoAbiBoCpuUnmap),0,0},
        {action,0,0,0,sizeof(NativeAdrenoAbiDeviceInfo)},
        {action,0,sizeof(NativeAdrenoAbiBoImport),0,sizeof(NativeAdrenoAbiBoAllocReply)},
        {action,0,sizeof(NativeAdrenoAbiSubmitBatch),0,sizeof(NativeAdrenoAbiSubmitReply)}};
    if(selector<1 || selector>sizeof(table)/sizeof(table[0]))return kIOReturnUnsupported;
    zorn26_application_native_return225(reinterpret_cast<uintptr_t>(this),reinterpret_cast<uintptr_t>(args),selector,1,0);
    const auto raw=IOUserClient::externalMethod(selector,args,const_cast<IOExternalMethodDispatch *>(&table[selector-1]),this,nullptr);
    zorn26_application_native_return225(reinterpret_cast<uintptr_t>(this),reinterpret_cast<uintptr_t>(args),selector,3,uint32_t(raw));
    return raw;
}
IOReturn ZornGen7AppIoClient26::clientMemoryForType(UInt32 token,IOOptionBits *options,IOMemoryDescriptor **out)
{
    if(out)*out=nullptr;if(!out || !options || !serial_ || !token || token>ViewCount)return kIOReturnBadArgument;
    IOLockLock(serial_);auto done=[&](IOReturn raw){IOLockUnlock(serial_);return raw;};
    if(!live_ || closing_ || viewError_ || !execution_ || !process_ || attemptRaw_)return done(kIOReturnNotReady);
    if(current_task()!=openingTask_)return done(kIOReturnNotPermitted);
    // Recheck a cached view too;quarantined or retired backing cannot grant a
    // new CPU lease. The descriptor identity is retained across XNU unmap.
    IOMemoryDescriptor *actual=nullptr;auto raw=owner_->copyApplicationIoView(*this,*execution_,*process_,token,actual);if(raw)return done(raw);
    auto &view=views_[token-1];if(view.descriptor)actual->release();else view.descriptor=actual;
    view.descriptor->retain();*out=view.descriptor;*options=kIOMapAnywhere|(zorn_direct_wc_enabled?kIOMapWriteCombineCache:kIOMapCopybackCache);return done(kIOReturnSuccess);
}
IOReturn ZornGen7AppIoClient26::clientClose()
{
    if(!serial_)return kIOReturnNotReady;IOLockLock(serial_);
    if(!live_ || closing_ || viewError_){IOLockUnlock(serial_);return kIOReturnNotReady;}
    closing_=true;closingThread_=current_thread();
    const bool tracing261=attempted_&&zorn_failure_begin261(reinterpret_cast<uintptr_t>(this),failureToken261_,0,1);
    // No acquisition attempted means normal metadata-only close. A failed
    // or partial attempt remains pinned;do not invent a rollback/release.
    auto raw=attempted_?attemptRaw_:kIOReturnSuccess;
    if(!raw)raw=dropViews(0);
    if(tracing261)zorn_failure_note261(ZornFailureViews261,uint32_t(raw),raw?ZornFailureBackend261:ZornFailureInfo261,ZornFailureGeneric261,0,0);
    if(!raw)appObservationEvent(reinterpret_cast<uintptr_t>(this),16,0,0);
    // One bounded synchronous completion continuation. Keep this exact
    // serialized clientClose thread/identity. Root reports pending only
    // before the chosen cleanup stage has run;never replay a partial release.
    uint64_t deadline=0;clock_interval_to_deadline(1000,NSEC_PER_MSEC,&deadline);
    auto completePending=[&](uint32_t stage,auto operation){
        for(unsigned observations=0;;++observations){
            bool pending=false;const auto result=operation(&pending);
            if(tracing261)zorn_failure_note261(stage,uint32_t(result),pending?ZornFailurePending261:result?ZornFailureBackend261:ZornFailureInfo261,ZornFailureGeneric261,observations,0);
            if(result!=kIOReturnBusy || !pending)return result;
            // Use the original one-second native close budget,also cap the
            // number of observations if the clock stops advancing.
            if(observations>=999 || mach_absolute_time()>=deadline){
                if(tracing261)zorn_failure_note261(stage,uint32_t(kIOReturnTimeout),ZornFailureBackend261,ZornFailureInFlight261,observations,0);return kIOReturnTimeout;}
            // No issuer/startup/Root operation lock is held across this sleep.
            // The client serial lock prevents methods/new maps during Close.
            IOSleep(1);
        }
    };
    if(!raw && attempted_)raw=completePending(ZornFailureCloseProcess261,[&](bool *pending){
        return owner_->closeApplicationProcess(*this,*execution_,process_,pending);});
    if(!raw && attempted_)appObservationEvent(reinterpret_cast<uintptr_t>(this),32,0,0);
    if(!raw && attempted_)raw=completePending(ZornFailureCloseOob261,[&](bool *pending){
        return owner_->releaseApplicationOob(*this,*execution_,pending);});
    if(!raw && attempted_)appObservationEvent(reinterpret_cast<uintptr_t>(this),64,0,0);
    if(!raw && attempted_)raw=completePending(ZornFailureCloseExecution261,[&](bool *pending){
        return owner_->closeApplicationExecution(*this,execution_,pending);});
    appObservationEvent(reinterpret_cast<uintptr_t>(this),(!raw && attempted_)?128:0,0,uint32_t(raw),true);
    if(tracing261)zorn_failure_end261(failureToken261_);
    if(attempted_)zorn_failure_finish261(failureToken261_,uint32_t(raw));
    task_t task=TASK_NULL;if(!raw){live_=false;task=openingTask_;openingTask_=TASK_NULL;}
    IOLockUnlock(serial_);
    if(!raw){if(service_)service_->returnClientSlot(this);if(task)task_deallocate(task);terminate();if(pinned_){pinned_=false;release();}}return raw;
}
void ZornGen7AppIoClient26::free()
{
    // A live/failed object has an explicit pin and must not reach free(). Do
    // not silently release descriptors/backing still possibly visible to VM.
    if(views_ && (!live_ || !attempted_) && !viewError_){IODelete(views_,View,ViewCount);views_=nullptr;}
    if(service_ && !attempted_)service_->returnClientSlot(this);
    if(service_)service_->release();service_=nullptr;
    if(serial_)IOLockFree(serial_);serial_=nullptr;
    if(openingTask_){task_deallocate(openingTask_);openingTask_=TASK_NULL;}
    if(authorityOwner_)authorityOwner_->release();authorityOwner_=nullptr;
    if(owner_)owner_->release();owner_=nullptr;IOUserClient::free();
}
