/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7OwnedRegulatorProxy.h"
namespace ZornGen7Rpmh {
NativeOwnedRegulatorProxy::NativeOwnedRegulatorProxy(const ZornGen7Clock::ActualClockSupplierFields &f,NativeCoreConsumer &c,
    NativeCommandCache &cache,NativeReservation &reservation,IORecursiveLock *startup,IOLock *gate,int32_t min,int32_t max,bool enable):
 startup_(startup),proxy_gate_(gate),min_(min),max_(max),enable_requested_(enable),
 voltage_(f.voltage,&c,f.arc,&f.voter,cache,reservation,f.notifiers),
 enable_(f.voltage,f.enable,&c,f.arc,&f.voter,cache,reservation,f.notifiers){}
OwnedProxyResult NativeOwnedRegulatorProxy::applyActualHeldProxyGate(IOLock *held)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !held || held!=proxy_gate_ || !startup_ || IORecursiveLockHaveLock(startup_))return {};
    if(attempted_)return result_;attempted_=true;
    auto error=[&](int32_t raw){result_.assessment=OwnedProxyAssessment::ForwardErrorRetained;
        result_.source_return_available=true;result_.source_return=raw;};
    if(max_>0 && min_<=max_) {
        result_.voltage=voltage_.setActualRange(min_,max_);
        if(!result_.voltage.source_return_available){result_.assessment=OwnedProxyAssessment::NativeVoltageUnavailable;return result_;}
        if(result_.voltage.source_return){error(result_.voltage.source_return);return result_;}
    }
    // Source qcom,proxy-consumer-current is absent for the exact admitted
    // first nodes; no set_load operation or successful load return is invented.
    if(enable_requested_) {
        result_.enable=enable_.enableActual();
        if(!result_.enable.source_return_available){result_.assessment=OwnedProxyAssessment::NativeEnableUnavailable;return result_;}
        if(result_.enable.source_return){error(result_.enable.source_return);return result_;}
    }
    result_.assessment=OwnedProxyAssessment::SourceProxyForwardReturned;
    result_.source_return_available=true;result_.source_return=0;return result_;
}
NativeOwnedSuppliedRegulatorProxy::NativeOwnedSuppliedRegulatorProxy(NativeOwnedArcCore &core,NativeCoreConsumer &consumer,
    NativeCommandCache &cache,NativeReservation &reservation,IORecursiveLock *startup,IOLock *gate,int32_t min,int32_t max,bool enable):
 startup_(startup),proxy_gate_(gate),min_(min),max_(max),enable_requested_(enable),
 enable_(core,consumer,cache,reservation,startup),voltage_(enable_,cache,reservation){}
bool NativeOwnedSuppliedRegulatorProxy::prepareActualHeldStartup()
{
    if(prepared_ || !startup_ || !IORecursiveLockHaveLock(startup_) || !proxy_gate_)return false;
    prepared_=enable_.prepareActualHeldStartup();return prepared_;
}
OwnedSuppliedProxyResult NativeOwnedSuppliedRegulatorProxy::applyActualHeldProxyGate(IOLock *held)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !held || held!=proxy_gate_ || !startup_ || IORecursiveLockHaveLock(startup_) || !prepared_)return result_;
    if(attempted_)return result_;attempted_=true;
    auto error=[&](int32_t raw){result_.proxy.assessment=OwnedProxyAssessment::ForwardErrorRetained;
        result_.proxy.source_return_available=true;result_.proxy.source_return=raw;};
    if(max_>0 && min_<=max_) {
        result_.voltage=voltage_.setActualRange(min_,max_);result_.proxy.voltage=result_.voltage.last;
        if(!result_.voltage.source_return_available){result_.proxy.assessment=OwnedProxyAssessment::NativeVoltageUnavailable;return result_;}
        if(result_.voltage.source_return){error(result_.voltage.source_return);return result_;}
    }
    // Exact MMCX proxy-current property absent; no set_load return invented.
    if(enable_requested_) {
        result_.enable=enable_.enableActual();result_.proxy.enable=result_.enable.last;
        if(!result_.enable.source_return_available){result_.proxy.assessment=OwnedProxyAssessment::NativeEnableUnavailable;return result_;}
        if(result_.enable.source_return){error(result_.enable.source_return);return result_;}
    }
    result_.proxy.assessment=OwnedProxyAssessment::SourceProxyForwardReturned;
    result_.proxy.source_return_available=true;result_.proxy.source_return=0;return result_;
}

}
