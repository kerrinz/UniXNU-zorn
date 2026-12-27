/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_ARC_SOURCE_H
#define ZORN_GEN7_OWNED_ARC_SOURCE_H
#include "ZornGen7ArcAggregate.h"
#include "ZornGen7RpmhXoClock.h"
#include "ZornGen7CommandDbResourceReader.h"
class ZornGen7DarwinBoardOwner;
namespace ZornGen7Rpmh {
class NativeOwnedArcCore;
enum class OwnedArcAssessment : uint32_t {
    InputUnavailable,NativeAllocationRetained,FileRejected,VersionUnavailable,
    SourceErrorRetained,SourceArrayPrepared,FirstVoterPrepared,LaterVoterPrepared
};
struct OwnedArcSourceResult {
    OwnedArcAssessment assessment;ZornCommandDbFileStatus file_status;
    bool source_error_available;int32_t source_error;
    uint32_t levels_decoded,voters_initialized;
};
struct OwnedArcSourcesResult {OwnedArcSourceResult last;uint32_t groups_prepared;};
// Real persistent CPU field owner for the retained K80 ARC probe input prefix.
// The actual immutable file/version/scratch lifetime is pinned by the board.
// Addr and aux bytes come from that file, never a supplied successful lookup.
// Owns the full source sibling array, levels and empty aggregate caches.
// Only the first voter is initialized before its core registration; remaining
// requests stay zero until their real sequential registration is implemented.
// It does NOT register regulator devices, apply constraints/proxy consumers,
// send defaults, establish live capture identity, or grant power/map rights.
// Original source errors remain raw; partial fields/allocations/locks remain
// owned. Build checks execute no decoder, source constructor, native or target.
class NativeOwnedArcSource final {
private:
    friend class ::ZornGen7DarwinBoardOwner;
    friend class NativeOwnedArcCore;
    friend class NativeOwnedArcEnable;
    NativeOwnedArcSource(const ActualXoCommandDbSnapshot &,IOLock *,size_t source_group);
    NativeOwnedArcSource(NativeCommandDbResourceReader &,IOLock *,size_t source_group);
    static bool admitsSource(const uint8_t (&)[32]);
    OwnedArcSourceResult bindActualSource(IORecursiveLock *actual_held_startup);
    OwnedArcSourceResult initializeFirstActualVoter(IORecursiveLock *actual_held_startup);
    OwnedArcSourceResult initializeNextActualVoter(IORecursiveLock *actual_held_startup,size_t source_voter);
    // Explicit alternative input;resource construction never makes or qualifies
    // a whole-file snapshot. Both actual input owners outlive this source.
    union Input {
        ActualXoCommandDbSnapshot snapshot;
        NativeCommandDbResourceReader *reader;
        explicit Input(const ActualXoCommandDbSnapshot &s):snapshot(s){}
        explicit Input(NativeCommandDbResourceReader &r):reader(&r){}
    };
    const Input input_;const bool resource_route_;
    IOLock *const aggregate_lock_;const size_t group_;
    void bindActualResourceHeld();
    uint32_t address_=0,levels_[16]{};int32_t level_count_=0,voter_count_=0;
    ArcVoter voters_[4]{};ArcRequest active_{},sleep_{};
    bool always_wait_=false,next_wait_=false,sleep_sent_=false,attempted_=false;
    ActualArcFields fields_;OwnedArcSourceResult result_{};
    static bool overlap(const void *,size_t,const void *,size_t);
    NativeOwnedArcSource(const NativeOwnedArcSource &)=delete;
    NativeOwnedArcSource &operator=(const NativeOwnedArcSource &)=delete;
};
}
#endif
