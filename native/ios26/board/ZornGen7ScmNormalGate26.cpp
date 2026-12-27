// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7ScmNormalGate26.h"
#include "ZornGen7ScmNormalGate26C.h"
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
namespace {
IORecursiveLock *normalScmGate=nullptr; // Kernel-lifetime gate;never torn down.
bool normal(){constexpr uint64_t aif=(1ULL<<6)|(1ULL<<7)|(1ULL<<8);
    return preemption_enabled() && !ml_at_interrupt_context() &&
        !(__builtin_arm_rsr64("DAIF")&aif);}
}
bool ZornGen7ScmNormalSequence26::prepare()
{
    if(!normal())return false;
    if(__atomic_load_n(&normalScmGate,__ATOMIC_ACQUIRE))return true;
    auto *created=IORecursiveLockAlloc();if(!created)return false;
    IORecursiveLock *empty=nullptr;
    if(!__atomic_compare_exchange_n(&normalScmGate,&empty,created,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        IORecursiveLockFree(created); // Unpublished losing allocation only.
    return true;
}
bool ZornGen7ScmNormalSequence26::heldByCurrentThread()
{
    auto *gate=__atomic_load_n(&normalScmGate,__ATOMIC_ACQUIRE);
    return normal() && gate && IORecursiveLockHaveLock(gate);
}
bool ZornGen7ScmNormalSequence26::acquire()
{
    if(held_ || !normal())return false;
    auto *gate=__atomic_load_n(&normalScmGate,__ATOMIC_ACQUIRE);
    if(!gate || IORecursiveLockHaveLock(gate))return false;
    IORecursiveLockLock(gate);held_=gate;return true;
}
void ZornGen7ScmNormalSequence26::release()
{
    if(!held_)return;
    auto *gate=held_;held_=nullptr;IORecursiveLockUnlock(gate);
}

extern "C" bool zorn26_scm_normal_begin(struct zorn26_scm_normal_scope *scope)
{
    if(!scope || scope->held || !normal() || !ZornGen7ScmNormalSequence26::prepare())return false;
    auto *gate=__atomic_load_n(&normalScmGate,__ATOMIC_ACQUIRE);
    if(!gate || IORecursiveLockHaveLock(gate))return false;
    IORecursiveLockLock(gate);scope->held=gate;return true;
}
extern "C" void zorn26_scm_normal_end(struct zorn26_scm_normal_scope *scope)
{
    if(!scope || !scope->held)return;
    auto *gate=__atomic_load_n(&normalScmGate,__ATOMIC_ACQUIRE);
    if(scope->held!=gate || !gate || !IORecursiveLockHaveLock(gate))return;
    scope->held=nullptr;IORecursiveLockUnlock(gate);
}
