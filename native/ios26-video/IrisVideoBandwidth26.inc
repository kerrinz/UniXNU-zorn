/* SPDX-License-Identifier: GPL-2.0-only */
// Included in the board's native ICC voter. Startup serializes consumers;
// domainGate protects graph membership and publication of the CommandDB rows.
IOReturn ZornGen7IccVoter26::setVideoBandwidth(IORecursiveLock *startup, bool enable)
{
    if (!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup))
        return kIOReturnNotReady;
    auto &s = *storage_;
    using Phase = Storage::VideoPhase;
    if (!s.recommitReady || s.videoPhase == Phase::Retained) return kIOReturnNotReady;
    if (enable && s.videoPhase == Phase::Held) return kIOReturnExclusiveAccess;
    if (!enable && s.videoPhase != Phase::Held) return kIOReturnNotOpen;

    if (s.videoPhase == Phase::Empty) {
        IORecursiveLockLock(s.domainGate);
        bool ready = prepareCnocSlice() && prepareGraphSlice(
            Source::cnoc_provider_end, Source::provider_count, Source::cnoc_node_end,
            Source::node_count, Source::cnoc_bcm_end, Source::bcm_count);
        for (size_t i = 0; ready && i < 3; ++i) {
            const auto &route = Source::video_routes[i];
            NativePath *path = nullptr;
            s.videoOwners[i] = s.bindPath(route.ids, route.count, s.videoRequests[i], path);
            ready = s.videoOwners[i] && s.rsc.forwardAllowed();
        }
        if (ready) s.transport.binding_count = Source::bcm_count;
        s.videoPhase = ready ? Phase::Prepared : Phase::Retained;
        IORecursiveLockUnlock(s.domainGate);
        if (!ready) return kIOReturnNotReady;
    }
    // Vendor set_bw(INT_MAX, INT_MAX) clamps average to each bus's maximum.
    // Each video path owns separate requests on the existing shared nodes.
    for (size_t i = 0; i < 3; ++i) {
        if (!s.rsc.forwardAllowed()) {
            s.videoPhase = Phase::Retained;
            return kIOReturnNotReady;
        }
        const auto avg = enable ? Source::video_routes[i].startupAvgKbps : 0u;
        const auto result = s.videoOwners[i]->setActualBandwidth(avg, 0);
        if (result.assessment != IccApplyAssessment::SourceReturned ||
            !result.source_return_available || result.source_return || !s.rsc.forwardAllowed()) {
            s.videoPhase = Phase::Retained;
            return kIOReturnNotReady;
        }
    }
    s.videoPhase = enable ? Phase::Held : Phase::Prepared;
    return kIOReturnSuccess;
}
