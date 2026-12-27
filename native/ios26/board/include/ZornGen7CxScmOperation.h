/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7ColdBoot.h"
#include "ZornGen7ScmGpuInit.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7ColdBoot {
class CxScmSession {
    friend class CxScmRegisterOperation;
protected:
    CxScmSession() = default;
    ~CxScmSession() = default;
    CxScmSession(const CxScmSession &) = delete;
    CxScmSession &operator=(const CxScmSession &) = delete;
private:
    // Complete confirms the actual K80 CX resource and the already held,
    // exclusive normal-thread SCM session for this request and both calls.
    // The owner retains that session, including all continuations, through
    // this operation and retains resources after an uncertain return.
    virtual OperationResult checkHeldCxRegisterSession(const IORecursiveLock &startup_gate,
        ZornGen7ScmRegisters::Convention, uint32_t gpu_request, uint32_t entry_budget_per_call) const = 0;
};

// Concrete operation only. It implements the actual two source calls and
// retains all raw frames; no complete21-step abstract backend is fabricated.
class CxScmRegisterOperation final {
public:
    CxScmRegisterOperation(ZornGen7ScmRegisters::Convention,uint32_t gpu_request,
        uint32_t explicit_entry_budget_per_call);
    CxScmRegisterOperation(const CxScmRegisterOperation &)=delete;
    CxScmRegisterOperation &operator=(const CxScmRegisterOperation &)=delete;
    OperationResult run(const CxScmSession &,const IORecursiveLock &actualStartupGate);
    uint32_t gpuRequest() const {return gpu_request_;}
private:
    const ZornGen7ScmRegisters::Convention convention_;
    const uint32_t gpu_request_,entry_budget_;
    bool attempted_=false;
    OperationResult operation_{Disposition::Unavailable,StatusDomain::Unavailable,0,0};
    ZornGen7ScmGpuInit::Result result_{};
};
}
