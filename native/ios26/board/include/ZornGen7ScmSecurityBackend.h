/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_SCM_SECURITY_BACKEND_H
#define ZORN_GEN7_SCM_SECURITY_BACKEND_H
#include "ZornGen7CxScmOperation.h"
namespace ZornGen7ColdBoot {
// A concrete startup host admits the live session before entering the SCM leaf.
class ScmSecurityBackend : public Backend {
public:
    OperationResult initializeSecurityRegisters() override;
protected:
    /* Actual K80 admission must supply every value; no feature/convention or
     * work-budget default. Construction executes no native operation.
     */
    ScmSecurityBackend(ZornGen7ScmRegisters::Convention, uint32_t gpu_request,
        uint32_t entry_budget_per_call);
    ~ScmSecurityBackend() override = default; /* never releases secure resources */
    __attribute__((visibility("hidden"))) OperationResult initializeSecurityRegistersWithSession(
        const CxScmSession &, const IORecursiveLock &startup_gate);
    uint32_t cxScmGpuRequest() const { return operation_.gpuRequest(); }
private:
    CxScmRegisterOperation operation_;
};
}
#endif
