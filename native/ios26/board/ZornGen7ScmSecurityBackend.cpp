/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ScmSecurityBackend.h"
namespace ZornGen7ColdBoot {
ScmSecurityBackend::ScmSecurityBackend(ZornGen7ScmRegisters::Convention convention,
    uint32_t request,uint32_t budget):operation_(convention,request,budget){}
OperationResult ScmSecurityBackend::initializeSecurityRegisters()
{
    return {Disposition::Unavailable,StatusDomain::Unavailable,0,0};
}
OperationResult ScmSecurityBackend::initializeSecurityRegistersWithSession(
    const CxScmSession &session,const IORecursiveLock &startup)
{
    return operation_.run(session,startup);
}
static_assert(__is_abstract(ScmSecurityBackend), "No fabricated complete backend");
}
