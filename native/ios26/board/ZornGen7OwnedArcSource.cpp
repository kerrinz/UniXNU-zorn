/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7OwnedArcSource.h"
#include "ZornGen7ArcSourceMetadata.inc"
namespace ZornGen7Rpmh {
namespace {uint32_t le32(const uint8_t *p){return uint32_t(p[0])|(uint32_t(p[1])<<8u)|(uint32_t(p[2])<<16u)|(uint32_t(p[3])<<24u);}}
NativeOwnedArcSource::NativeOwnedArcSource(const ActualXoCommandDbSnapshot &snapshot,IOLock *lock,size_t group):
 input_(snapshot),resource_route_(false),aggregate_lock_(lock),group_(group),fields_{lock,voters_,4,&voter_count_,levels_,16,&level_count_,
 &address_,&always_wait_,&next_wait_,&sleep_sent_,&active_,&sleep_}{}
NativeOwnedArcSource::NativeOwnedArcSource(NativeCommandDbResourceReader &reader,IOLock *lock,size_t group):
 input_(reader),resource_route_(true),aggregate_lock_(lock),group_(group),fields_{lock,voters_,4,&voter_count_,levels_,16,&level_count_,
 &address_,&always_wait_,&next_wait_,&sleep_sent_,&active_,&sleep_}{}
void NativeOwnedArcSource::bindActualResourceHeld()
{
    // Called only with the same startup and aggregate gates held. The actual
    // reader copies bounded AUX bytes;no successful lookup is supplied by caller.
    result_.file_status=ZCDF_ARGUMENT; // No strict whole-file/version result.
    if(group_>=ZornGen7ArcSourceMetadata::group_count || !input_.reader)return;
    const auto &metadata=ZornGen7ArcSourceMetadata::groups[group_];
    CommandDbResource actual;uint8_t aux[32]{};
    const auto raw=input_.reader->copyActualResource(metadata.resource,actual,aux,sizeof(aux));
    auto error=[&](int32_t e){result_.assessment=OwnedArcAssessment::SourceErrorRetained;
        result_.source_error_available=true;result_.source_error=e;};
    if(raw==CommandDbReadStatus::Missing){error(-19);return;}
    if(raw==CommandDbReadStatus::Capacity){error(-22);return;}
    if(raw!=CommandDbReadStatus::Available)return;
    address_=actual.address;
    if(!address_){error(-19);return;}
    if(((address_>>16u)&7u)!=3u || !actual.auxBytes || actual.auxBytes>sizeof(aux) || actual.auxBytes%2u){error(-22);return;}
    level_count_=int32_t(actual.auxBytes/2u);
    for(int32_t i=0;i<level_count_;++i){
        levels_[i]=uint32_t(aux[2u*size_t(i)])|(uint32_t(aux[2u*size_t(i)+1u])<<8u);
        if(i>0 && !levels_[i]){level_count_=i;break;}
    }
    result_.levels_decoded=uint32_t(level_count_);always_wait_=metadata.always_wait;
    if(!metadata.count || metadata.count>4)return;
    voter_count_=int32_t(metadata.count);result_.assessment=OwnedArcAssessment::SourceArrayPrepared;
}
bool NativeOwnedArcSource::admitsSource(const uint8_t (&actual)[32])
{
    for(const auto &digest:ZornGen7ArcSourceMetadata::digests) {
        bool same=true;for(size_t i=0;i<32;++i)if(actual[i]!=digest[i]){same=false;break;}
        if(same)return true;
    }
    return false;
}
bool NativeOwnedArcSource::overlap(const void *a,size_t n,const void *b,size_t m)
{
    if(!n || !m)return false;const uintptr_t x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    if(!x || !y || n-1u>UINTPTR_MAX-x || m-1u>UINTPTR_MAX-y)return true;
    return x<=y+m-1u && y<=x+n-1u;
}
OwnedArcSourceResult NativeOwnedArcSource::bindActualSource(IORecursiveLock *startup)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup || !IORecursiveLockHaveLock(startup) || !aggregate_lock_)return {};
    IOLockLock(aggregate_lock_);auto done=[&]{const auto saved=result_;IOLockUnlock(aggregate_lock_);return saved;};
    if(attempted_)return done();attempted_=true;
    if(resource_route_){bindActualResourceHeld();return done();}
    const auto &s=input_.snapshot;
    if(group_>=ZornGen7ArcSourceMetadata::group_count || s.scratch_capacity>ZCDF_MAX_ENTRIES || overlap(s.bytes,s.byte_count,this,sizeof(*this)) ||
       overlap(s.scratch,s.scratch_capacity*sizeof(*s.scratch),this,sizeof(*this)))return done();
    ZornCommandDbFileSummary summary{};
    result_.file_status=ZornCommandDbDecodeFile(s.bytes,s.byte_count,s.scratch,s.scratch_capacity,&summary);
    if(result_.file_status!=ZCDF_OK){result_.assessment=OwnedArcAssessment::FileRejected;return done();}
    if(le32(summary.header_raw)!=s.independently_expected_version){result_.assessment=OwnedArcAssessment::VersionUnavailable;return done();}
    const auto &metadata=ZornGen7ArcSourceMetadata::groups[group_];const ZornCommandDbFileEntry *entry=nullptr;
    for(size_t i=0;i<summary.entry_count;++i) {
        bool same=true;for(size_t j=0;j<8;++j)if(s.scratch[i].raw[j]!=metadata.resource[j]){same=false;break;}
        if(same){entry=&s.scratch[i];break;}
    }
    auto error=[&](int32_t raw){result_.assessment=OwnedArcAssessment::SourceErrorRetained;
        result_.source_error_available=true;result_.source_error=raw;};
    if(!entry || !le32(entry->raw+16)){error(-19);return done();}
    address_=le32(entry->raw+16);
    // Exact cmd_db_read_slave_id derives the enum from the actual address.
    if(((address_>>16u)&7u)!=3u){error(-22);return done();}
    const size_t bytes=entry->aux_bytes;
    if(!bytes || bytes>32 || bytes%2u){error(-22);return done();}
    if(entry->aux_file_offset>s.byte_count || bytes>s.byte_count-entry->aux_file_offset)return done();
    const auto *aux=s.bytes+entry->aux_file_offset;level_count_=int32_t(bytes/2u);
    for(int32_t i=0;i<level_count_;++i) {
        levels_[i]=uint32_t(aux[2u*size_t(i)])|(uint32_t(aux[2u*size_t(i)+1u])<<8u);
        if(i>0 && !levels_[i]){level_count_=i;break;}
    }
    result_.levels_decoded=uint32_t(level_count_);always_wait_=metadata.always_wait;
    // Full source sibling counts, not only the consumer selected by GPUCC.
    if(!metadata.count || metadata.count>4)return done();
    voter_count_=int32_t(metadata.count);
    result_.assessment=OwnedArcAssessment::SourceArrayPrepared;return done();
}
OwnedArcSourceResult NativeOwnedArcSource::initializeFirstActualVoter(IORecursiveLock *startup)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup || !IORecursiveLockHaveLock(startup) || !aggregate_lock_)return {};
    IOLockLock(aggregate_lock_);auto done=[&]{const auto saved=result_;IOLockUnlock(aggregate_lock_);return saved;};
    if(!attempted_ || result_.assessment!=OwnedArcAssessment::SourceArrayPrepared)return done();
    if(group_>=ZornGen7ArcSourceMetadata::group_count || voter_count_<=0 || level_count_<=0)return done();
    const auto &source=ZornGen7ArcSourceMetadata::groups[group_].voters[0];auto &voter=voters_[0];
    auto error=[&](int32_t raw){result_.assessment=OwnedArcAssessment::SourceErrorRetained;
        result_.source_error_available=true;result_.source_error=raw;};
    if(!(source.sets&3u)){error(-22);return done();}
    voter.set_active=(source.sets&1u)!=0;voter.set_sleep=(source.sets&2u)!=0;
    if(source.initial_present) {
        int32_t index=0;for(;index<level_count_;++index)if(source.initial_level<=levels_[index])break;
        if(index==level_count_){error(-22);return done();}
        voter.req.reg[0]=uint32_t(index);voter.req.valid|=1u;
    }
    result_.voters_initialized=1;
    // Only the CPU input prefix is prepared. Linux core registration, applying
    // constraints/proxy consumers between siblings and any default send remain
    // subsequent actual steps; this is deliberately not a probe-return0.
    result_.assessment=OwnedArcAssessment::FirstVoterPrepared;return done();
}
OwnedArcSourceResult NativeOwnedArcSource::initializeNextActualVoter(IORecursiveLock *startup,size_t index)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup || !IORecursiveLockHaveLock(startup) || !aggregate_lock_)return {};
    IOLockLock(aggregate_lock_);auto done=[&]{const auto saved=result_;IOLockUnlock(aggregate_lock_);return saved;};
    // Sole caller derives the previous core/proxy completion from this same
    // owner's actual results, never an externally supplied successful token.
    if(!attempted_ || (result_.assessment!=OwnedArcAssessment::FirstVoterPrepared &&
        result_.assessment!=OwnedArcAssessment::LaterVoterPrepared) || group_>=ZornGen7ArcSourceMetadata::group_count || !index ||
        voter_count_<=0 || index>=size_t(voter_count_) || index>=4 ||
        index!=result_.voters_initialized || level_count_<=0) {IOLockUnlock(aggregate_lock_);return {};}
    const auto &source=ZornGen7ArcSourceMetadata::groups[group_].voters[index];auto &voter=voters_[index];
    auto error=[&](int32_t raw){result_.assessment=OwnedArcAssessment::SourceErrorRetained;
        result_.source_error_available=true;result_.source_error=raw;};
    if(!(source.sets&3u)){error(-22);return done();}
    voter.set_active=(source.sets&1u)!=0;voter.set_sleep=(source.sets&2u)!=0;
    if(source.initial_present) {
        int32_t selected=0;for(;selected<level_count_;++selected)if(source.initial_level<=levels_[selected])break;
        if(selected==level_count_){error(-22);return done();}
        voter.req.reg[0]=uint32_t(selected);voter.req.valid|=1u;
    }
    ++result_.voters_initialized;result_.assessment=OwnedArcAssessment::LaterVoterPrepared;return done();
}
}
