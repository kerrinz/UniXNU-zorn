/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>
struct IOLock {unsigned identity;};
struct IORecursiveLock {bool held=false;};
inline bool IORecursiveLockHaveLock(IORecursiveLock *p){return p && p->held;}
namespace MmcxTest {
struct State {
    uint64_t daif=0;unsigned allocations=0,failAllocation=0,prepareCalls=0,voltageCalls=0,enableCalls=0,disableCalls=0;
    bool prepared=true,returned=true;int raw=0;int32_t low=0,high=0;
    std::vector<void *> memory;std::vector<const void *> actors;
};
extern State state;
}
#define __builtin_arm_rsr64(x) (MmcxTest::state.daif)
inline void *IOMallocZero(size_t n){auto &s=MmcxTest::state;if(++s.allocations==s.failAllocation)return nullptr;auto *p=std::calloc(1,n);assert(p);s.memory.push_back(p);return p;}
class ZornGen7DarwinBoardOwner;
namespace ZornGen7Rpmh {
struct NativeCommandCache {};struct NativeReservation {};struct NativeRegulatorNotifiers {};
struct ActualCoreVoltageFields {};struct ActualCoreEnableFields {};struct ActualCoreDisableFields {};
struct ActualArcFields {};struct ArcVoter {};
struct NativeCoreConsumer {unsigned id;};
struct CoreVoltageResult {bool source_return_available=false;int32_t source_return=0;unsigned tag=0;};
struct CoreEnableResult {bool source_return_available=false;int32_t source_return=0;unsigned tag=0;};
struct CoreDisableResult {bool source_return_available=false;int32_t source_return=0;unsigned tag=0;};
class NativeOwnedArcCore {
public:
    ActualCoreVoltageFields voltage_;ActualCoreEnableFields enable_;ActualCoreDisableFields disable_;
    struct {ActualArcFields arc;ArcVoter voter;} supplier_;
    NativeRegulatorNotifiers notifiers_;NativeOwnedArcCore *supply_=nullptr;
    NativeCoreConsumer supply_consumer_{2};IOLock dependent_{0};
};
struct UncoupledArcCoreEnable {
    const ActualCoreVoltageFields *voltage;const NativeCoreConsumer *consumer;
    UncoupledArcCoreEnable(const ActualCoreVoltageFields &v,const ActualCoreEnableFields &,NativeCoreConsumer *c,
        const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &):voltage(&v),consumer(c){}
};
struct UncoupledArcCoreVoltage {
    const ActualCoreVoltageFields *voltage;const NativeCoreConsumer *consumer;
    UncoupledArcCoreVoltage(const ActualCoreVoltageFields &v,NativeCoreConsumer *c,
        const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &):voltage(&v),consumer(c){}
};
struct UncoupledArcCoreDisable {
    const ActualCoreVoltageFields *voltage;const NativeCoreConsumer *consumer;
    UncoupledArcCoreDisable(const ActualCoreVoltageFields &v,const ActualCoreEnableFields &,const ActualCoreDisableFields &,NativeCoreConsumer *c,
        const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &):voltage(&v),consumer(c){}
};
}
