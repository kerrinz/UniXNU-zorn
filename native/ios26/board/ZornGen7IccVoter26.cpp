/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7IccVoter26.h"
#include "ZornGen7RscRuntime26.h"
#include "ZornGen7NativeIccVoterOperation.h"
#include "ZornGen7NativeIccProvider.h"
#include "ZornGen7IccHlosSource26.inc"
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <string.h>
OSDefineMetaClassAndStructors(ZornGen7IccVoter26,OSObject)
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
uint32_t le32(const uint8_t *p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
struct Domain final : ZornGen7Icc::NativeDomain {
    Domain(IORecursiveLock *gate,const volatile bool *synced):NativeDomain(gate,synced){}
    bool bind(ZornGen7Icc::NativeVoter &v){return attachActualVoter(v);}
    bool bind(ZornGen7Icc::NativeProvider &p){return attachActualProvider(p);}
    bool bind(ZornGen7Icc::NativeNode &n){return attachActualNode(n);}
    bool bind(ZornGen7Icc::NativePath &p){return attachActualRequests(p);}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
}
namespace {
using namespace ZornGen7Icc;
namespace Source=ZornGen7IccHlosSource26;
// These are the actual native framework's persistent canonical objects. No
// instance is executed by the host build and none represents a supplied peer.
struct ProviderRecord {
    bool interSet=false;size_t count=1;
    ActualProviderVoterBinding binding;
    ActualProviderFields fields;NativeProvider provider;
    ProviderRecord(Domain &d,NativeVoter *&v,ZornGen7Rpmh::NativeBatchController &b,const ActualVoterRpmhFields &t):
        binding{&v,&b,&t},fields{&interSet,&count,&binding,1},provider(d,NativeProviderOps::MiCodeQcomRpmh,fields){}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
struct NodeRecord {
    const Source::Node &source;
    uint32_t initAvg=0,initPeak=0; // Exact installed get_bw callback's SOFTWARE initial values.
    uint16_t channels,buswidth,scaleNum,scaleDen;bool toggle,clockEnabled=false;
    NativeIccClock *clock;
    NativeBcm *bcms[3]{};size_t bcmCount=0;
    ActualNodeProviderFields providerFields;ActualNodeFields fields;NativeNode node;
    NodeRecord(Domain &d,NativeProvider &p,const Source::Node &n,NativeIccClock &c):
        source(n),channels(n.channels),buswidth(n.buswidth),scaleNum(n.scaleNum),scaleDen(n.scaleDen),toggle(n.toggle),clock(n.clock?&c:nullptr),
        providerFields{&scaleNum,&scaleDen,&clock,&toggle,&clockEnabled},
        fields{&initAvg,&initPeak,&buswidth,&channels,bcms,3,&bcmCount,&p,&providerFields},node(d,fields){}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
struct BcmRecord {
    const Source::Bcm &source;
    NativeNode *nodes[Source::max_bcm_members]{};size_t count;
    uint32_t address,unit,enable,perf;uint16_t width;uint8_t vcd,reserved;
    uint64_t scale;bool keepalive,early,qosProxy;
    ActualBcmFields fields;NativeBcm bcm;NativeBcmVoterOperation::Owner *operation=nullptr;
    VoterOperationResult initialResult{},proxyResult{},recommitResult{};
    bool initialReturned=false,proxyReturned=false,recommitReturned=false;
    BcmRecord(NativeVoter &v,const Source::Bcm &s,uint32_t address,const uint8_t *aux):
        source(s),count(s.count),address(address),unit(le32(aux)?le32(aux):1u),enable(s.enable),perf(s.perf),
        width(uint16_t(aux[4]|uint16_t(aux[5])<<8)),vcd(aux[6]),reserved(aux[7]),scale(s.scale?s.scale:1000u),
        keepalive(s.keepalive),early(s.early),qosProxy(s.qosProxy),
        fields{nodes,Source::max_bcm_members,&count,&enable,&perf,&unit,&width,&scale,&keepalive,&early},bcm(v,fields)
        {if(!width)width=1;} // Exact qcom_icc_bcm_init normalization,not guessed hardware data.
    static void *operator new(size_t,void *p)noexcept{return p;}
};
}
struct ZornGen7IccVoter26::Storage {
    IORegistryEntry &root;OSObject &treeOwner,&snapshotOwner,&clockOwner;ZornGen7RscRuntime26 &rsc;
    ZornGen7Rpmh::NativeCommandCache &cache;ZornGen7Rpmh::NativeReservation &reservation;
    union Input {
        ZornGen7Rpmh::ActualXoCommandDbSnapshot snapshot;
        ZornGen7Rpmh::NativeCommandDbResourceReader *reader;
        explicit Input(const ZornGen7Rpmh::ActualXoCommandDbSnapshot &s):snapshot(s){}
        explicit Input(ZornGen7Rpmh::NativeCommandDbResourceReader &r):reader(&r){}
    };
    const Input input;const bool resourceRoute;
    ZornGen7Icc::NativeIccClock &ubwcClock;
    IORegistryEntry *node=nullptr,*drv=nullptr;
    OSObject *properties[16]{};size_t propertyCount=0;
    IORecursiveLock *domainGate=nullptr,*voterGate=nullptr;
    bool synced=false; // New native ICC CPU sync state, not external-client/hardware proof.
    bool sourceInit=true,hasAmc=false,crmPresent=false,standalone=false;
    uint32_t tcsWait=0;
    ZornCommandDbFileEntry *entries=nullptr;ZornCommandDbFileSummary summary{};
    ZornCommandDbFileStatus decodeStatus=ZCDF_ARGUMENT;
    Domain *domain=nullptr;ZornGen7Icc::NativeVoter *voter=nullptr;
    ZornGen7Rpmh::NativeBatchSlot sleep,wake;
    ZornGen7Rpmh::NativeBatchController *batch=nullptr;
    ProviderRecord *providers[Source::provider_count]{};NodeRecord *nodes[Source::node_count]{};
    BcmRecord *bcms[Source::bcm_count]{};
    ZornGen7Icc::ActualBcmCommandFields commands[Source::bcm_count]{};
    ZornGen7Icc::ActualVoterRpmhFields transport{};
    ZornGen7Icc::NativeRequest *requests[Source::path_count]{};
    ZornGen7Icc::NativePath *path=nullptr;
    ZornGen7Icc::NativeConstraintApplication::Owner *bandwidth=nullptr;
    ZornGen7Icc::NativeRequest *tbuRequests[Source::tbu_path_count]{};
    ZornGen7Icc::NativePath *tbuPath=nullptr;
    ZornGen7Icc::NativeConstraintApplication::Owner *tbuBandwidth=nullptr;
    NativeRequest *displayRequests[Source::display_path_count]{};
    NativeConstraintApplication::Owner *displayBandwidth=nullptr;
    bool displayHeld=false,displayRetained=false,displayGraphAttempted=false;
    bool tbuRaiseAttempted=false,tbuRaised=false,tbuLowerAttempted=false,tbuLowered=false;
    IccApplyResult tbuRaiseResult{},tbuLowerResult{};
    bool attempted=false,ready=false,graphAttempted=false,graphReady=false;
    bool initialAttempted=false,initialReady=false,proxyAttempted=false,proxyReady=false,recommitAttempted=false,recommitReady=false;
    bool bandwidthAttempted=false,bandwidthReturned=false,bandwidthReady=false;IccApplyResult bandwidthResult{};
    bool hostUnvoteAttempted=false,hostUnvoteReturned=false,hostUnvoteReady=false;
    bool hostAverageAttempted=false,hostAverageReturned=false;uint32_t hostAverageMbps=0;
    IccApplyResult hostUnvoteResult{},hostAverageResult{};
    Storage(IORegistryEntry &root,OSObject &tree,ZornGen7RscRuntime26 &r,
        ZornGen7Rpmh::NativeCommandCache &c,ZornGen7Rpmh::NativeReservation &q,
        const ZornGen7Rpmh::ActualXoCommandDbSnapshot &s,OSObject &snapshotOwner,NativeIccClock &clock,OSObject &clockOwner):
        root(root),treeOwner(tree),snapshotOwner(snapshotOwner),clockOwner(clockOwner),rsc(r),cache(c),reservation(q),input(s),resourceRoute(false),ubwcClock(clock){}
    Storage(IORegistryEntry &root,OSObject &tree,ZornGen7RscRuntime26 &r,
        ZornGen7Rpmh::NativeCommandCache &c,ZornGen7Rpmh::NativeReservation &q,ZornGen7Rpmh::NativeCommandDbResourceReader &reader,
        OSObject &sourceOwner,NativeIccClock &clock,OSObject &clockOwner):
        root(root),treeOwner(tree),snapshotOwner(sourceOwner),clockOwner(clockOwner),rsc(r),cache(c),reservation(q),input(reader),resourceRoute(true),ubwcClock(clock){}
    NativeConstraintApplication::Owner *bindPath(const uint32_t *ids, size_t count,
        NativeRequest **requests, NativePath *&pathOut);
    OSObject *copy(const char *key){
        if(propertyCount==16)return nullptr;OSObject *p=node->copyProperty(key);if(p)properties[propertyCount++]=p;return p;
    }
    bool bytes(const char *key,const void *value,size_t count){
        auto *data=OSDynamicCast(OSData,copy(key));return data && data->getLength()==count &&
            (!count || (data->getBytesNoCopy() && !memcmp(data->getBytesNoCopy(),value,count)));
    }
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7IccVoter26::create(IORegistryEntry &root,OSObject &tree,
    ZornGen7RscRuntime26 &rsc,ZornGen7Rpmh::NativeCommandCache &cache,ZornGen7Rpmh::NativeReservation &reservation,
    const ZornGen7Rpmh::ActualXoCommandDbSnapshot &snapshot,OSObject &snapshotOwner,
    ZornGen7Icc::NativeIccClock &clock,OSObject &clockOwner,ZornGen7IccVoter26 *&out)
{return createInput(root,tree,rsc,cache,reservation,&snapshot,nullptr,snapshotOwner,clock,clockOwner,out);}
IOReturn ZornGen7IccVoter26::createResources(IORegistryEntry &root,OSObject &tree,
    ZornGen7RscRuntime26 &rsc,ZornGen7Rpmh::NativeCommandCache &cache,ZornGen7Rpmh::NativeReservation &reservation,
    ZornGen7Rpmh::NativeCommandDbResourceReader &reader,OSObject &sourceOwner,
    ZornGen7Icc::NativeIccClock &clock,OSObject &clockOwner,ZornGen7IccVoter26 *&out)
{return createInput(root,tree,rsc,cache,reservation,nullptr,&reader,sourceOwner,clock,clockOwner,out);}
IOReturn ZornGen7IccVoter26::createInput(IORegistryEntry &root,OSObject &tree,
    ZornGen7RscRuntime26 &rsc,ZornGen7Rpmh::NativeCommandCache &cache,ZornGen7Rpmh::NativeReservation &reservation,
    const ZornGen7Rpmh::ActualXoCommandDbSnapshot *snapshot,ZornGen7Rpmh::NativeCommandDbResourceReader *reader,
    OSObject &snapshotOwner,ZornGen7Icc::NativeIccClock &clock,OSObject &clockOwner,ZornGen7IccVoter26 *&out)
{
    if(out || !normal() || !rsc.forwardAllowed() || bool(snapshot)==bool(reader) ||
       (snapshot && (!snapshot->bytes || snapshot->byte_count<ZCDF_HEADER_BYTES || !snapshot->independently_expected_version)))return kIOReturnNotReady;
    auto *object=new ZornGen7IccVoter26;if(!object)return kIOReturnNoMemory;
    if(!object->init()){object->release();return kIOReturnNoMemory;}
    object->retain();object->pinned_=true;out=object;
    root.retain();tree.retain();rsc.retain();snapshotOwner.retain();clockOwner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    object->storage_=reader ? new(memory)Storage(root,tree,rsc,cache,reservation,*reader,snapshotOwner,clock,clockOwner) :
        new(memory)Storage(root,tree,rsc,cache,reservation,*snapshot,snapshotOwner,clock,clockOwner);
    return object->prepare()?kIOReturnSuccess:kIOReturnNotReady;
}
bool ZornGen7IccVoter26::prepare()
{
    if(!storage_ || !normal())return false;auto &s=*storage_;
    if(s.attempted)return false;s.attempted=true;
    s.node=IORegistryEntry::fromPath("soc/rsc@17a00000/drv@2/bcm_voter",gIODTPlane,nullptr,nullptr,&s.root);
    if(!s.node)return false;
    s.drv=s.node->copyParentEntry(gIODTPlane);
    if(!s.drv || !s.rsc.ownsIccVoterParent(*s.drv,s.cache,s.reservation))return false;
    constexpr char compatible[]="qcom,bcm-voter",path[]="/soc/rsc@17a00000/drv@2/bcm_voter";
    constexpr uint8_t sourcePhandle[]={0,0,0,0x25};
    if(!s.bytes("compatible",compatible,sizeof(compatible)) || !s.bytes("k80,source-path",path,sizeof(path)) ||
       !s.bytes("k80,source-phandle",sourcePhandle,sizeof(sourcePhandle)))return false;
    // These exact properties are absent from the retained source node. Read
    // actual native absence; no guessed CRM peer or transport flags supplied.
    constexpr const char *absent[]={"qcom,no-amc","qcom,tcs-wait","qcom,crm-name","reg"};
    for(const char *key:absent)if(s.copy(key))return false;
    s.hasAmc=true;s.tcsWait=1u;s.crmPresent=false; // Exact source !no-amc/default ACTIVE_ONLY/absent CRM branches.
    if(s.resourceRoute) {
        if(s.input.reader->copyActualStandalone(s.standalone)!=ZornGen7Rpmh::CommandDbReadStatus::Available)return false;
    } else {
    s.entries=static_cast<ZornCommandDbFileEntry *>(IOMallocZero(sizeof(ZornCommandDbFileEntry)*ZCDF_MAX_ENTRIES));
    if(!s.entries)return false;
    s.decodeStatus=ZornCommandDbDecodeFile(s.input.snapshot.bytes,s.input.snapshot.byte_count,s.entries,ZCDF_MAX_ENTRIES,&s.summary);
    if(s.decodeStatus!=ZCDF_OK || le32(s.summary.header_raw)!=s.input.snapshot.independently_expected_version)return false;
    static_assert(ZCDF_HEADER_BYTES==144,"Pinned8slave CommandDB header including checksum/reserved");
    // cmd_db_is_standalone consumes reserved bit0, after a real ready snapshot.
    // This field is not guessed from DT, absence of an RSC, or a prior boot.
    s.standalone=(le32(s.summary.header_raw+140)&1u)!=0;
    }
    s.domainGate=IORecursiveLockAlloc();s.voterGate=IORecursiveLockAlloc();
    if(!s.domainGate || !s.voterGate || s.domainGate==s.voterGate)return false;
    void *domain=IOMallocZero(sizeof(Domain));if(!domain)return false;
    s.domain=new(domain)Domain(s.domainGate,&s.synced);
    void *voter=IOMallocZero(sizeof(ZornGen7Icc::NativeVoter));if(!voter)return false;
    s.voter=::new(voter)ZornGen7Icc::NativeVoter(*s.domain,s.voterGate,&s.sourceInit);
    if(!s.domain->bind(*s.voter))return false;
    void *batch=IOMallocZero(sizeof(ZornGen7Rpmh::NativeBatchController));if(!batch)return false;
    s.batch=::new(batch)ZornGen7Rpmh::NativeBatchController(s.cache,s.reservation,s.domainGate,{&s.sleep,&s.wake,&s.standalone});
    if(!prepareGraph())return false;
    s.ready=true;return true;
    // Canonical CPU graph and qualified address/aux bindings are prepared.
    // No full-provider publication, init vote, QoS, bandwidth or native IO is issued here.
}
bool ZornGen7IccVoter26::prepareGraphSlice(size_t firstProvider, size_t lastProvider,
    size_t firstNode, size_t lastNode, size_t firstBcm, size_t lastBcm)
{
    auto &s = *storage_;
    // Bind all required resources uniquely from THIS already decoded and
    // version-qualified snapshot before publishing any native BCM command row.
    for(size_t i=firstBcm;i<lastBcm;++i) {
        const auto &src=Source::bcms[i];const size_t len=strlen(src.name);
        if(!len || len>8 || !src.count || src.count>Source::max_bcm_members || src.provider>=Source::provider_count)return false;
        uint32_t address=0;uint8_t copiedAux[8]{};const uint8_t *actualAux=nullptr;
        if(s.resourceRoute){
            uint8_t id[8]{};for(size_t k=0;k<len;++k)id[k]=uint8_t(src.name[k]);
            ZornGen7Rpmh::CommandDbResource actual;
            if(s.input.reader->copyActualAuxPrefix(id,actual,copiedAux,sizeof(copiedAux),sizeof(copiedAux))!=
                ZornGen7Rpmh::CommandDbReadStatus::Available || actual.matchingEntries!=1 ||
                actual.auxBytes<sizeof(copiedAux) || !actual.address)return false;
            address=actual.address;actualAux=copiedAux;
        } else {
        const ZornCommandDbFileEntry *found=nullptr;
        for(size_t j=0;j<s.summary.entry_count;++j) {
            const auto &row=s.entries[j];bool matches=true;
            for(size_t k=0;k<8;++k)if(row.raw[k]!=(k<len?uint8_t(src.name[k]):0u)){matches=false;break;}
            if(matches){if(found)return false;found=&row;}
        }
        if(!found || found->aux_bytes<8 || found->aux_file_offset>s.input.snapshot.byte_count ||
           s.input.snapshot.byte_count-found->aux_file_offset<8)return false;
        address=le32(found->raw+16);if(!address)return false;
            actualAux=s.input.snapshot.bytes+found->aux_file_offset;
        }
        void *memory=IOMallocZero(sizeof(BcmRecord));if(!memory)return false;
        s.bcms[i]=new(memory)BcmRecord(*s.voter,src,address,actualAux);
        s.commands[i]={&s.bcms[i]->bcm,&s.bcms[i]->address,&s.bcms[i]->vcd};
    }
    for(size_t i=firstProvider;i<lastProvider;++i) {
        void *memory=IOMallocZero(sizeof(ProviderRecord));if(!memory)return false;
        s.providers[i]=new(memory)ProviderRecord(*s.domain,s.voter,*s.batch,s.transport);
        if(!s.domain->bind(s.providers[i]->provider))return false;
    }
    for(size_t i=firstNode;i<lastNode;++i) {
        const auto &src=Source::nodes[i];if(src.provider>=Source::provider_count || !s.providers[src.provider] || !src.buswidth || !src.channels)return false;
        for(size_t j=0;j<i;++j)if(Source::nodes[j].id==src.id)return false;
        void *memory=IOMallocZero(sizeof(NodeRecord));if(!memory)return false;
        s.nodes[i]=new(memory)NodeRecord(*s.domain,s.providers[src.provider]->provider,src,s.ubwcClock);
        if(!s.domain->bind(s.nodes[i]->node))return false;
    }
    for(size_t i=firstBcm;i<lastBcm;++i) {
        auto &b=*s.bcms[i];
        for(size_t j=0;j<b.count;++j) {
            const size_t index=b.source.nodes[j];if(index<firstNode || index>=lastNode || !s.nodes[index])return false;
            auto &n=*s.nodes[index];if(!(Source::bcm_provider_masks[i] & (1u << n.source.provider)) || n.bcmCount>=3)return false;
            for(size_t k=0;k<j;++k)if(b.source.nodes[k]==index)return false;
            b.nodes[j]=&n.node;n.bcms[n.bcmCount++]=&b.bcm; // Same canonical objects in both source membership directions.
        }
        void *memory=IOMallocZero(sizeof(NativeBcmVoterOperation::Owner));if(!memory)return false;
        b.operation=::new(memory)NativeBcmVoterOperation::Owner(b.bcm,*s.batch,s.transport,&b.keepalive,&b.qosProxy);
    }
    return true;
}

NativeConstraintApplication::Owner *ZornGen7IccVoter26::Storage::bindPath(const uint32_t *ids, size_t count,
    NativeRequest **requests, NativePath *&pathOut)
{
    auto &s = *this;
    for (size_t i = 0; i < count; ++i) {
        NodeRecord *node = nullptr;
        for (auto *candidate : s.nodes) {
            if (candidate && candidate->source.id == ids[i]) {
                node = candidate;
                break;
            }
        }
        if (!node) return nullptr;
        if (i + 1 < count) {
            bool linked = false;
            for (size_t link = 0; link < node->source.linkCount; ++link) {
                if (node->source.links[link] == ids[i + 1]) linked = true;
            }
            if (!linked) return nullptr;
        }
        void *memory = IOMallocZero(sizeof(NativeRequest));
        if (!memory) return nullptr;
        requests[i] = ::new(memory) NativeRequest(node->node);
    }
    void *pathMemory = IOMallocZero(sizeof(NativePath));
    if (!pathMemory) return nullptr;
    pathOut = ::new(pathMemory) NativePath(*s.domain, requests, count, count);
    if (!s.domain->bind(*pathOut)) return nullptr;
    void *owner = IOMallocZero(sizeof(NativeConstraintApplication::Owner));
    return owner ? ::new(owner) NativeConstraintApplication::Owner(*pathOut) : nullptr;
}

bool ZornGen7IccVoter26::prepareGraph()
{
    if (!storage_ || !normal()) return false;
    auto &s = *storage_;
    if (s.graphAttempted || !s.domain || !s.voter || !s.batch || !s.rsc.forwardAllowed()) return false;
    s.graphAttempted = true;
    s.transport = {&s.crmPresent, &s.hasAmc, &s.tcsWait, s.commands, Source::gpu_startup_bcm_count, Source::bcm_count};
    if (!prepareGraphSlice(0, Source::gpu_startup_provider_count, 0, Source::gpu_startup_node_count,
                           0, Source::gpu_startup_bcm_count)) return false;
    s.bandwidth = s.bindPath(Source::gpu_path, Source::path_count, s.requests, s.path);
    if (!s.bandwidth) return false;
    s.tbuBandwidth = s.bindPath(Source::tbu_path, Source::tbu_path_count, s.tbuRequests, s.tbuPath);
    s.graphReady = s.tbuBandwidth != nullptr;
    return s.graphReady;
}

IOReturn ZornGen7IccVoter26::prepareDisplayRegisterBandwidth(IORecursiveLock *startup)
{
    if (!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup)) return kIOReturnNotReady;
    auto &s = *storage_;
    if (!s.recommitReady || s.displayGraphAttempted || !s.rsc.forwardAllowed()) return kIOReturnNotReady;
    s.displayGraphAttempted = true;
    IORecursiveLockLock(s.domainGate);
    auto finish = [&](IOReturn result) { IORecursiveLockUnlock(s.domainGate); return result; };
    // No BCM sends occur in this graph construction. The live voter sees
    // only its four existing bindings until every display object is attached.
    if (!prepareGraphSlice(Source::gpu_startup_provider_count, Source::provider_count,
                           Source::gpu_startup_node_count, Source::node_count,
                           Source::gpu_startup_bcm_count, Source::bcm_count)) return finish(kIOReturnNotReady);
    NativePath *path = nullptr;
    s.displayBandwidth = s.bindPath(Source::display_path, Source::display_path_count, s.displayRequests, path);
    if (!s.displayBandwidth || !s.rsc.forwardAllowed()) return finish(kIOReturnNotReady);
    s.transport.binding_count = Source::bcm_count;
    return finish(kIOReturnSuccess);
}

// Source bcm_init initial-vote branches only. Explicitly distinct from CPU
// graph preparation: this method contains real RPMh calls and requires the
// owning board's held startup gate and same actual live RSC transport.
IOReturn ZornGen7IccVoter26::initializeInitialVotes(IORecursiveLock *startup)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup))return kIOReturnNotReady;
    auto &s=*storage_;if(s.initialAttempted)return kIOReturnNotReady;s.initialAttempted=true;
    // Display BCMs enter the existing voter only through the display request.
    for(size_t i=0;i<Source::gpu_startup_bcm_count;++i) {
        auto *b=s.bcms[i];if(!b || !b->operation || !s.rsc.forwardAllowed())return kIOReturnNotReady;
        if(!b->source.keepalive && !b->source.early)continue;
        b->initialResult=b->operation->initializeKeepalive();b->initialReturned=true;
        const auto &r=b->initialResult;
        // Preserve actual raw source return and all pending request/storage
        // inside the retained owner. No default0,errno conversion or retry.
        if(r.assessment!=VoterOperationAssessment::SourceReturned || !r.source_return_available ||
           r.source_return || !r.domain_barrier_retired || !r.commit.commit_cpu_links_retired ||
           !s.rsc.forwardAllowed())return kIOReturnNotReady;
    }
    s.initialReady=true;return kIOReturnSuccess;
}
bool ZornGen7IccVoter26::sourceReady() const
{return storage_ && storage_->ready && storage_->domain && storage_->voter && storage_->batch && storage_->graphReady && storage_->rsc.forwardAllowed();}
void ZornGen7IccVoter26::free(){if(pinned_)return;OSObject::free();}

IOReturn ZornGen7IccVoter26::acquireQosProxy(IORecursiveLock *startup)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup))return kIOReturnNotReady;
    auto &s=*storage_;if(!s.initialReady || s.proxyAttempted)return kIOReturnNotReady;s.proxyAttempted=true;
    for(size_t i=0;i<Source::gpu_startup_bcm_count;++i) {
        auto *b=s.bcms[i];if(!b || !b->operation || !s.rsc.forwardAllowed())return kIOReturnNotReady;
        if(!b->source.qosProxy)continue;
        b->proxyResult=b->operation->acquireQosProxy();b->proxyReturned=true;
        const auto &r=b->proxyResult;
        if(r.assessment!=VoterOperationAssessment::SourceReturned || !r.source_return_available ||
           r.source_return || !r.domain_barrier_retired || !r.original_keepalive_restored ||
           !r.commit.commit_cpu_links_retired || !s.rsc.forwardAllowed())return kIOReturnNotReady;
    }
    s.proxyReady=true;return kIOReturnSuccess;
}
IOReturn ZornGen7IccVoter26::recommitNormalQos(IORecursiveLock *startup)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup))return kIOReturnNotReady;
    auto &s=*storage_;if(!s.proxyReady || s.recommitAttempted)return kIOReturnNotReady;s.recommitAttempted=true;
    for(size_t i=0;i<Source::gpu_startup_bcm_count;++i) {
        auto *b=s.bcms[i];if(!b || !b->operation || !s.rsc.forwardAllowed())return kIOReturnNotReady;
        if(!b->source.qosProxy)continue;
        b->recommitResult=b->operation->recommitAfterNormalQosUse();b->recommitReturned=true;
        const auto &r=b->recommitResult;
        if(r.assessment!=VoterOperationAssessment::SourceReturned || !r.source_return_available ||
           r.source_return || !r.domain_barrier_retired || !r.commit.commit_cpu_links_retired ||
           !s.rsc.forwardAllowed())return kIOReturnNotReady;
    }
    s.recommitReady=true;return kIOReturnSuccess;
}

IOReturn ZornGen7IccVoter26::setTbuPowerBandwidth(IORecursiveLock *startup,bool raise)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup))return kIOReturnNotReady;
    auto &s=*storage_;
    if(!s.recommitReady || !s.tbuBandwidth || !s.rsc.forwardAllowed())return kIOReturnNotReady;
    if(raise){if(s.tbuRaiseAttempted || s.tbuLowerAttempted)return kIOReturnNotReady;s.tbuRaiseAttempted=true;}
    else{if(!s.tbuRaised || s.tbuLowerAttempted)return kIOReturnNotReady;s.tbuLowerAttempted=true;}
    // Exact arm-smmu-qcom-pm.c:avg0/peak1000 on,avg0/peak0 off.
    // Units already are ICC kB/s;do not apply MBps_to_icc multiplication.
    auto &result=raise?s.tbuRaiseResult:s.tbuLowerResult;
    result=s.tbuBandwidth->setActualBandwidth(0u,raise?1000u:0u);
    if(result.assessment!=IccApplyAssessment::SourceReturned || !result.source_return_available ||
       result.source_return || !s.rsc.forwardAllowed())return kIOReturnNotReady;
    if(raise)s.tbuRaised=true;else s.tbuLowered=true;
    return kIOReturnSuccess;
}
IOReturn ZornGen7IccVoter26::setDisplayRegisterBandwidth(IORecursiveLock *startup, uint32_t peak)
{
    if (!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup)) return kIOReturnNotReady;
    auto &s = *storage_;
    if (!s.recommitReady || !s.displayBandwidth || s.displayRetained || !s.rsc.forwardAllowed()) {
        return kIOReturnNotReady;
    }
    if (peak != 0 && peak != 14000 && peak != 140000 && peak != 310000) return kIOReturnBadArgument;
    if (peak && s.displayHeld) return kIOReturnExclusiveAccess;
    if (!peak && !s.displayHeld) return kIOReturnNotOpen;
    const auto result = s.displayBandwidth->setActualBandwidth(0, peak);
    if (result.assessment != IccApplyAssessment::SourceReturned || !result.source_return_available ||
        result.source_return || !s.rsc.forwardAllowed()) {
        s.displayRetained = true;
        return kIOReturnNotReady;
    }
    s.displayHeld = peak != 0;
    return kIOReturnSuccess;
}

IOReturn ZornGen7IccVoter26::applyBootstrapBandwidth(IORecursiveLock *startup,uint32_t peak)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup) || !peak)return kIOReturnNotReady;
    auto &s=*storage_;if(!s.recommitReady || !s.bandwidth || s.bandwidthAttempted)return kIOReturnNotReady;
    s.bandwidthAttempted=true;
    // Actual pinned gen7_gmu_first_boot uses avg0 and kBps_to_icc(ddr_table[bus_min]).
    // IccInputs provides its actual validated bin-invariant source scalar.
    s.bandwidthResult=s.bandwidth->setActualBandwidth(0u,peak);s.bandwidthReturned=true;
    const auto &r=s.bandwidthResult;
    if(r.assessment!=IccApplyAssessment::SourceReturned || !r.source_return_available ||
       r.source_return || !s.rsc.forwardAllowed())return kIOReturnNotReady;
    s.bandwidthReady=true;return kIOReturnSuccess;
    // No startup-complete unvote here: that source call follows real CM3/HFI
    // startup and features,which remain separate pending lifecycle steps.
}

IOReturn ZornGen7IccVoter26::finishHostBootstrap(IORecursiveLock *startup)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup))return kIOReturnNotReady;
    auto &s=*storage_;if(!s.bandwidthReady || !s.bandwidth || s.hostUnvoteAttempted)return kIOReturnNotReady;
    s.hostUnvoteAttempted=true;s.hostUnvoteResult=s.bandwidth->setActualBandwidth(0u,0u);s.hostUnvoteReturned=true;
    const auto &r=s.hostUnvoteResult;
    if(r.assessment!=IccApplyAssessment::SourceReturned || !r.source_return_available || r.source_return || !s.rsc.forwardAllowed())return kIOReturnNotReady;
    s.hostUnvoteReady=true;return kIOReturnSuccess;
}
IOReturn ZornGen7IccVoter26::applyHostAverageMbps(IORecursiveLock *startup,uint32_t average)
{
    if(!sourceReady() || !normal() || !startup || !IORecursiveLockHaveLock(startup) || average>UINT32_MAX/1000u)return kIOReturnNotReady;
    auto &s=*storage_;if(!s.hostUnvoteReady || !s.bandwidth || s.hostAverageAttempted)return kIOReturnNotReady;
    s.hostAverageAttempted=true;s.hostAverageMbps=average;
    // Exact retained interconnect.h MBps_to_icc(x)=x*1000;peak0 is source
    // gen7_gmu_bus_set's separate HLOS average path,not a guessed idle vote.
    s.hostAverageResult=s.bandwidth->setActualBandwidth(average*1000u,0u);s.hostAverageReturned=true;
    const auto &r=s.hostAverageResult;
    if(r.assessment!=IccApplyAssessment::SourceReturned || !r.source_return_available || r.source_return || !s.rsc.forwardAllowed())return kIOReturnNotReady;
    return kIOReturnSuccess;
    // Native source ignores this ICC return;this candidate's approved failure
    // contract stops/retains on a real failure instead of claiming BW applied.
}
