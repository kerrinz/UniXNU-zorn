#!/usr/bin/env python3
"""Run the native selected-client close chain with explicit fence and hardware boundaries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


def function(source, signature):
    begin = source.index(signature)
    end = source.index('{', begin) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[begin:end]


HARNESS = r'''
#include "ZornActiveContextRetain303.h"
#include <cassert>
#include <cstdlib>
#include <new>
#include <vector>

using IOReturn = int;
constexpr int kIOReturnSuccess=0, kIOReturnBusy=1, kIOReturnTimeout=2, kIOReturnNotReady=3,
    kIOReturnBadArgument=4, kIOReturnIOError=5, kIOReturnNotPermitted=6;
constexpr uint64_t NSEC_PER_MSEC=1000000;
static void clock_interval_to_deadline(unsigned ms, uint64_t scale, uint64_t *out) { *out=ms*scale; }
using thread_t = unsigned;
constexpr unsigned THREAD_NULL=0, TASK_NULL=0;
static unsigned current_thread() { return 1; }
struct Lock { bool held=false; };
static bool IORecursiveLockHaveLock(Lock *lock) { return lock->held; }
static void IOLockUnlock(Lock *lock) { assert(lock->held); lock->held=false; }
static void IORecursiveLockLock(Lock *lock) { assert(!lock->held); lock->held=true; }
static void IORecursiveLockUnlock(Lock *lock) { IOLockUnlock(lock); }

enum class ZornGen7AppOperation26 { PrepareTables, Map, Submit, Wait, Close };
enum class ZornGen7ProcessTableOperation26 { RestoreKernel, DetachVm, RetireDetached };
enum {
    ZornFailureQuiesce261, ZornFailureBackend261, ZornFailureStatus261, ZornFailureReleaseAll261,
    ZornFailureRestore261, ZornFailureContext261, ZornFailureDetach261, ZornFailureRetire261
};
static unsigned native_adreno_trace_stage;
static void zorn_failure_note261(unsigned, uint32_t, unsigned, unsigned, unsigned, unsigned) {}
static void zorn26_client_close_reset242() {}
static void zorn26_client_event240(unsigned) {}
static void zorn26_application_prepare_event(uintptr_t, unsigned, uint32_t, uint32_t) {}
static void task_deallocate(unsigned task) { assert(task==2); }
static void IOFree(void *address, size_t) { ::operator delete(address); }

struct IOUserClient { unsigned releases=0; void release() { ++releases; } };
struct ZornGen7AppExecution26 {
    IOUserClient *client_;
    unsigned task_=2, refs=1;
    void release() { assert(refs==2); --refs; }
};
struct NativeAdrenoRingClock { void *owner; uint64_t (*now)(void *); int (*idle)(void *); };
struct Queue {
    IOReturn raw=0;
    bool pending=false, poisonedState=false;
    unsigned calls=0, detaches=0;
    unsigned outstanding() const { return pending; }
    bool poisoned() const { return poisonedState; }
    IOReturn waitAll(const NativeAdrenoRingClock *, uint32_t budget, bool *out)
    {
        assert(!budget);
        ++calls;
        if (out) *out=pending && raw==kIOReturnTimeout;
        return raw;
    }
    IOReturn detach() { ++detaches; assert(!pending); return 0; }
};
struct hhr_io {
    void *cookie;
    int (*guard)(void *);
    int (*read)(void *, uint32_t, uint32_t *);
    int (*write)(void *, uint32_t, uint32_t);
    int (*delay)(void *, unsigned);
};
struct IdleRing { unsigned checks=0; int raw=0; };
static int hhr_idle(hhr_io *, IdleRing *ring) { ++ring->checks; return ring->raw; }

class ZornGen7HostRing26;
struct ZornGen7ProcessTables26 {
    struct ClientStorage {
        unsigned &releaseCalls, &destroyed;
        struct Client {
            unsigned &calls;
            int raw=0;
            int releaseAll(NativeAdrenoRingClock *, unsigned budget)
            { assert(!budget); ++calls; return raw; }
        } client{releaseCalls};
        Queue submit, timer;
        ~ClientStorage() { assert(submit.detaches==1 && timer.detaches==1); ++destroyed; }
    };
    ClientStorage *clientState_=nullptr;
    ZornGen7HostRing26 *ringOwner_=nullptr;
    const void *domain_=nullptr;
    ZornGen7ProcessTables26 *ringNext_=nullptr;
    IOUserClient *clientOwner_=nullptr;
    unsigned clientTask_=2;
    bool clientOpen_=true, clientClosed_=false, submitAttached_=true, vmAttached_=true, vmDetached_=false;
    struct { bool poisoned=false, detached=false; } state_;
    struct {
        bool lost=false;
        bool poisoned() const { return lost; }
        bool hasPendingSubmissionResources() const { return false; }
    } vm_;
};

class ZornGen7HostRing26 {
public:
    struct Storage {
        Lock gate, appLock;
        Lock *appSerial=&appLock;
        bool issuer=false, failVmAtUnlock=false;
        thread_t appContextThread=0, appSerialThread=0, appOperationThread=0;
        ZornGen7ProcessTables26 *processClients=nullptr, *processSelected=nullptr;
        ZornGen7ProcessTables26 *appContextTarget=nullptr, *appOperationProcess=nullptr;
        ZornGen7AppExecution26 *appExecution=nullptr;
        ZornGen7AppOperation26 appOperationKind=ZornGen7AppOperation26::PrepareTables;
        bool appOperationPending=false, appFenceWaitExpired=false, hfi=false;
        uint32_t stopped=0, domain=0;
        struct { unsigned masks=0; void stopAndMask(){++masks;} } irq;
        Queue runtimeSubmit, native;
        uint64_t deadline=0;
        IdleRing ring;
        void lockIssuer(){ assert(!issuer); issuer=true; }
        void unlockIssuer(){
            assert(issuer); issuer=false;
            if (failVmAtUnlock && processSelected) processSelected->vm_.lost=true;
        }
    } s;
    Storage *storage_=&s;
    bool healthy=true, loseGuard=false, deferForeign=false;
    unsigned releases=0, destroyed=0;
    std::vector<ZornGen7ProcessTableOperation26> transitions;
    IOUserClient client;
    ZornGen7AppExecution26 execution{&client};
    ZornGen7ProcessTables26 process, *selected=&process;

    ZornGen7HostRing26() {
        process.clientState_=new ZornGen7ProcessTables26::ClientStorage{releases,destroyed};
        process.ringOwner_=this; process.domain_=&s.domain; process.clientOwner_=&client;
        s.processSelected=s.processClients=&process;
    }
    ~ZornGen7HostRing26() {
        assert(!s.issuer && !s.gate.held && !s.appLock.held && execution.refs==1);
        if (process.clientState_) ::operator delete(process.clientState_);
    }
    bool normal() const { return true; }
    bool bootstrapHealthy() const { return healthy && !s.stopped; }
    bool applicationOperationHeld() const { return bootstrapHealthy() && s.appOperationPending; }
    bool processExecutionHealthy() const { return applicationOperationHeld(); }
    bool processConnectionHeld(IOUserClient &c) const { return &c==&client && applicationOperationHeld(); }
    static uint64_t nativeNow(void *) { return 1; }
    static int nativeIdle(void *) { return 0; }
    static int guard(void *arg) { return static_cast<ZornGen7HostRing26 *>(arg)->loseGuard; }
    static int read(void *, uint32_t, uint32_t *) { return 0; }
    static int write(void *, uint32_t, uint32_t) { return 0; }
    static int delay(void *, unsigned) { return 0; }

    IOReturn quiesceKernelIo(uint32_t budget=0, bool *pending=nullptr);
    IOReturn closeProcessClient(IOUserClient &, ZornGen7ProcessTables26 &CLOSE_PENDING_ARG);
    IOReturn closeApplicationProcess(IOUserClient &, ZornGen7AppExecution26 &,
                                     ZornGen7ProcessTables26 *&, bool *pending);
    IOReturn finishApplicationOperation(ZornGen7AppExecution26 &, IOReturnFINISH_PENDING_ARG);
    IOReturn leaveApplicationContext(ZornGen7AppExecution26 &, bool);
    IOReturn beginApplicationOperation(IOUserClient &, ZornGen7AppOperation26 operation,
                                       ZornGen7AppExecution26 *&scope, bool *pending) {
        if (deferForeign) { if (pending) *pending=true; return kIOReturnBusy; }
        assert(!s.appLock.held);
        s.appLock.held=true;
        s.appSerialThread=s.appOperationThread=current_thread();
        s.appOperationKind=operation;
        s.appOperationPending=true;
        s.appOperationProcess=&process;
        s.appExecution=scope=&execution;
        ++execution.refs;
        return 0;
    }
    IOReturn transitionProcessTables(IOUserClient &, ZornGen7ProcessTableOperation26 op,
                                     ZornGen7ProcessTables26 *&p, unsigned, unsigned) {
        transitions.push_back(op);
        assert(!s.issuer && p==&process && process.clientClosed_);
        if (op==ZornGen7ProcessTableOperation26::RestoreKernel) {
            s.processSelected=nullptr; p->state_.detached=true;
        } else if (op==ZornGen7ProcessTableOperation26::DetachVm) {
            assert(p->state_.detached); p->vmDetached_=true;
        } else {
            assert(p->vmDetached_); p=nullptr; s.processClients=nullptr;
        }
        return 0;
    }
};

ACTUAL_METHODS

int main()
{
    {
        ZornGen7HostRing26 ring;
        auto &submit=ring.process.clientState_->submit;
        submit.raw=kIOReturnTimeout;
        submit.pending=true;
        bool pending=false;
        const auto first=ring.closeApplicationProcess(ring.client,ring.execution,ring.selected,&pending);
        assert(first==kIOReturnBusy && pending && !ring.s.stopped && !ring.s.irq.masks);
        assert(!ring.s.appLock.held && !ring.s.issuer && !ring.s.deadline);
        assert(ring.process.clientOpen_ && ring.process.clientState_ && ring.s.processSelected==ring.selected);
        assert(!ring.releases && !ring.destroyed && ring.transitions.empty() && !ring.s.ring.checks);
        submit.raw=0; submit.pending=false;
        assert(!ring.closeApplicationProcess(ring.client,ring.execution,ring.selected,&pending) && !pending);
        assert(!ring.s.stopped && !ring.s.irq.masks && !ring.selected);
        assert(ring.s.ring.checks==1 && ring.releases==1 && ring.destroyed==1 &&
               ring.client.releases==1 && ring.transitions.size()==3);
    }
    for (unsigned failure=0; failure<6; ++failure) {
        ZornGen7HostRing26 ring;
        auto &submit=ring.process.clientState_->submit;
        submit.raw=kIOReturnTimeout;
        submit.pending=failure!=0;
        ring.loseGuard=failure==1;
        ring.s.hfi=failure==2;
        ring.s.failVmAtUnlock=failure==3;
        if (failure==5) {
            submit.raw=0; submit.pending=false;
            ring.process.clientState_->client.raw=kIOReturnTimeout;
        }
        bool pending=false;
        auto raw=ring.closeApplicationProcess(ring.client,ring.execution,ring.selected,
                                               failure==4 ? nullptr : &pending);
        assert(raw==(failure==3 ? kIOReturnNotReady : kIOReturnTimeout));
        assert(!pending && ring.s.stopped && ring.s.irq.masks && ring.transitions.empty());
        assert(ring.process.clientOpen_ && ring.process.clientState_ && !ring.destroyed);
        assert(ring.releases==unsigned(failure==5));
    }
    {
        ZornGen7HostRing26 ring;
        ring.deferForeign=true;
        bool pending=false;
        assert(ring.closeApplicationProcess(ring.client,ring.execution,ring.selected,&pending)==kIOReturnBusy);
        assert(pending && !ring.s.stopped && !ring.releases && !ring.process.clientState_->submit.calls);
    }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = parser.parse_args()
    args.out.mkdir()
    ring = args.source / 'ZornGen7HostRing26.cpp'
    header = args.source / 'ZornGen7HostRing26.h'
    text = ring.read_text()
    methods = '\n\n'.join(function(text, 'IOReturn ZornGen7HostRing26::' + name + '(') for name in (
        'quiesceKernelIo', 'closeProcessClient', 'leaveApplicationContext',
        'finishApplicationOperation', 'closeApplicationProcess'))
    current = 'bool closeFencePending' in header.read_text()
    code = HARNESS.replace('CLOSE_PENDING_ARG', ', bool * = nullptr' if current else '')
    code = code.replace('FINISH_PENDING_ARG', ', bool = false' if current else '')
    fixture = args.out / 'fixture.cpp'
    fixture.write_text(code.replace('ACTUAL_METHODS', methods))
    binary = args.out / 'fixture'
    compile_command = ['xcrun', 'clang++', '-std=c++17', '-g', '-fsanitize=' + args.sanitizer,
                       '-I' + str(args.source.resolve()), str(fixture), '-o', str(binary)]
    env = os.environ | dict(ASAN_OPTIONS='symbolize=0', UBSAN_OPTIONS='symbolize=0:halt_on_error=1',
                            TSAN_OPTIONS='symbolize=0:halt_on_error=1')
    runs = []
    for command in (compile_command, [str(binary)]):
        result = subprocess.run(command, text=True, capture_output=True, env=env, timeout=120)
        runs.append(dict(command=command, exit=result.returncode, stdout=result.stdout, stderr=result.stderr))
        (args.out / 'commands.json').write_text(json.dumps(runs, indent=2) + '\n')
        if result.returncode:
            raise SystemExit(result.stderr or result.returncode)
    sources = (ring, header, args.source / 'ZornActiveContextRetain303.h', Path(__file__))
    result = dict(passed=True, controls=8, sanitizer=args.sanitizer, phone_access=False,
                  sources={str(p.resolve()): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources})
    (args.out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS selected-client pending close, later completion, and retention on failure')


if __name__ == '__main__':
    main()
