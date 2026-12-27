/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_ARC_STARTUP_H
#define ZORN_GEN7_OWNED_ARC_STARTUP_H
#include "ZornGen7OwnedRegulatorProxy.h"
namespace ZornGen7Rpmh {
enum class OwnedArcStartupStage : uint32_t {
    InputUnavailable,NativeAllocationRetained,InputsPinned,
    FirstSources,FirstCores,FirstProxies,UpstreamPrefixes,OrdinarySiblings,
    MmcxSuppliedCore,MmcxProxy,MmcxSiblings,MxcMmcxVoter,MxcGfxVoter,
    SourceForwardReturned
};
struct OwnedArcStartupResult {
    OwnedArcStartupStage stage;
    OwnedArcSourcesResult sources;
    OwnedArcCoresResult first_cores;
    OwnedProxyBatchResult first_proxies;
    OwnedUpstreamPrefixesResult upstream;
    OwnedSiblingResult ordinary_siblings;
    OwnedSuppliedCoreResult mmcx_core;
    OwnedSuppliedProxyResult mmcx_proxy;
    OwnedSiblingResult mmcx_siblings;
    OwnedSuppliedCoreResult mxc_supplied[2];
    bool actual_inputs_pinned,source_forward_returned;
};
// Private built-in source composition result, not a Linux platform-probe0,
// IOService bind/PM/stop observation or board resource/power/security lease.
// Every phase holds the actual nested result; no provided phase-success flag
// can replace a target operation. Actual error/unknown retains all resources.
// An explicit internal ordinary-sibling supply frontier is scheduled once,
// not retried as an errno or used to recover an unobservable request.
}
#endif
