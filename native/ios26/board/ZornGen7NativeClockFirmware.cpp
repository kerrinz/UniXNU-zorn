/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockFirmware.h"
#include "ZornGen7NativeClockRoot.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Clock {
struct NativeClockFirmwareNamespace::Provider {
    Provider *next;
    const NativeClockFirmwareNode *node;
    NativeClockProviderKind kind;
    NativeClockHardware *const *hardware;
    size_t count;
    NativeClockHardware *const *regmap;
    size_t regmap_count;
    OSObject *lifetime;
    const NativeClockObservedHardware *observed;size_t observed_count;
};
struct NativeClockFirmwareNamespace::Clkdev {
    Clkdev *next;
    const char *device, *connection;
    size_t device_extent, connection_extent;
    NativeClockHardware *hardware;
    OSObject *lifetime;
};
bool NativeClockFirmwareNamespace::span(const void *p,size_t count,size_t width,size_t alignment)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && count && width && count<=SIZE_MAX/width && !(at&(alignment-1u)) && count*width-1u<=UINTPTR_MAX-at;
}
bool NativeClockFirmwareNamespace::text(const char *p,size_t bytes)
{
    if (!span(p,bytes,1,1)) return false;
    for(size_t i=0;i<bytes;++i) if(!p[i]) return true;
    return false;
}
bool NativeClockFirmwareNamespace::equal(const char *a,size_t an,const char *b,size_t bn)
{
    if(!text(a,an)||!text(b,bn)) return false;
    for(size_t i=0;i<an && i<bn;++i) {if(a[i]!=b[i])return false;if(!a[i])return true;}
    return false;
}
bool NativeClockFirmwareNamespace::normal()
{
    constexpr uint64_t mask=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    return !(__builtin_arm_rsr64("DAIF")&mask);
}
bool NativeClockFirmwareNamespace::held() const
{return normal() && gate_ && IORecursiveLockHaveLock(gate_);}
ClockNamespaceAssessment NativeClockFirmwareNamespace::publishProvider(const NativeClockFirmwareNode &node,
    NativeClockProviderKind kind,NativeClockHardware *const *hardware,size_t count,OSObject &lifetime,NativeClockHardware *const *regmap,size_t regmap_count)
{
    if(!held()||retained_failure_||!node.lifetime ||
       (kind!=NativeClockProviderKind::Simple && kind!=NativeClockProviderKind::OneCell && kind!=NativeClockProviderKind::Qcom) ||
       (kind==NativeClockProviderKind::Simple && (node.clock_cells!=0 || count!=1)) ||
       (kind!=NativeClockProviderKind::Simple && node.clock_cells!=1) ||
       (kind!=NativeClockProviderKind::Qcom && (regmap || regmap_count)) ||
       (regmap_count && !span(regmap,regmap_count,sizeof(*regmap),alignof(NativeClockHardware *))) ||
       (count && !span(hardware,count,sizeof(*hardware),alignof(NativeClockHardware *))))
        return ClockNamespaceAssessment::InputUnavailable;
    auto *record=static_cast<Provider *>(IOMallocZero(sizeof(Provider)));
    if(!record) {retained_failure_=true;return ClockNamespaceAssessment::NativeAllocationRefused;}
    node.lifetime->retain();lifetime.retain();
    record->node=&node;record->kind=kind;record->hardware=hardware;record->count=count;record->regmap=regmap;record->regmap_count=regmap_count;record->lifetime=&lifetime;
    record->next=providers_;providers_=record;
    return ClockNamespaceAssessment::RecordPublished;
}
ClockNamespaceAssessment NativeClockFirmwareNamespace::publishObservedProvider(const NativeClockFirmwareNode &node,
    const NativeClockObservedHardware *observed,size_t count,OSObject &lifetime)
{
    if(!held() || retained_failure_ || !node.lifetime || node.clock_cells!=1 ||
       !span(observed,count,sizeof(*observed),alignof(NativeClockObservedHardware)))return ClockNamespaceAssessment::InputUnavailable;
    for(size_t i=0;i<count;++i) {
        if(!observed[i].hardware)return ClockNamespaceAssessment::InputUnavailable;
        for(size_t j=0;j<i;++j)if(observed[j].index==observed[i].index)return ClockNamespaceAssessment::InputUnavailable;
    }
    auto *record=static_cast<Provider *>(IOMallocZero(sizeof(Provider)));
    if(!record){retained_failure_=true;return ClockNamespaceAssessment::NativeAllocationRefused;}
    node.lifetime->retain();lifetime.retain();record->node=&node;record->lifetime=&lifetime;
    record->observed=observed;record->observed_count=count;record->next=providers_;providers_=record;
    return ClockNamespaceAssessment::RecordPublished; // A private CPU record, not a Linux/IOKit provider publication.
}
ClockNamespaceAssessment NativeClockFirmwareNamespace::publishClkdev(const char *device,size_t dn,
    const char *connection,size_t cn,NativeClockHardware &hardware,OSObject &lifetime)
{
    if(!held()||retained_failure_||(device?!text(device,dn):dn!=0)||
       (connection?!text(connection,cn):cn!=0)) return ClockNamespaceAssessment::InputUnavailable;
    auto *record=static_cast<Clkdev *>(IOMallocZero(sizeof(Clkdev)));
    if(!record) {retained_failure_=true;return ClockNamespaceAssessment::NativeAllocationRefused;}
    lifetime.retain();record->device=device;record->device_extent=dn;record->connection=connection;
    record->connection_extent=cn;record->hardware=&hardware;record->lifetime=&lifetime;
    *clkdev_tail_=record;clkdev_tail_=&record->next;
    return ClockNamespaceAssessment::RecordPublished;
}
bool NativeClockFirmwareNamespace::parse(const NativeClockFirmwareConsumer &consumer,
    const NativeClockRegistrationName &name,int32_t index,const NativeClockFirmwareSpecifier *&out,bool &found) const
{
    out=nullptr;found=false;
    if(consumer.node_state==ClockPropertyState::Absent) return consumer.node==nullptr;
    if(consumer.node_state!=ClockPropertyState::Present || !consumer.node || !consumer.lifetime) return false;
    const NativeClockFirmwareNode *node=consumer.node,*slow=node,*fast=node;
    while(node) {
        if(!node->lifetime || node->clocks_state==ClockPropertyState::Unobserved) return false;
        bool named_index_found=false;size_t selected=0;
        if(name.bytes) {
            if(!text(name.bytes,name.extent) || (node->name_count &&
              (!span(node->clock_names,node->name_count,sizeof(char *),alignof(char *)) ||
               !span(node->name_extents,node->name_count,sizeof(size_t),alignof(size_t))))) return false;
            for(size_t i=0;i<node->name_count;++i) {
                if(!text(node->clock_names[i],node->name_extents[i])) return false;
                if(equal(name.bytes,name.extent,node->clock_names[i],node->name_extents[i])) {selected=i;named_index_found=true;break;}
            }
        } else if(index>=0) {selected=static_cast<uint32_t>(index);}
        if(node->clocks_state==ClockPropertyState::Present) {
            if(node->clock_count && !span(node->clocks,node->clock_count,sizeof(*node->clocks),alignof(NativeClockFirmwareSpecifier))) return false;
            if((name.bytes?named_index_found:index>=0) && selected<node->clock_count) {
                const auto &spec=node->clocks[selected];
                if(!spec.provider || !spec.provider->lifetime || spec.argument_count!=spec.provider->clock_cells ||
                   (spec.argument_count && !span(spec.arguments,spec.argument_count,4,4))) return false;
                out=&spec;found=true;return true;
            }
        }
        // Exact of_parse_clkspec: a matched clock-name stops ancestor search
        // even when its clock specifier could not be parsed.
        if(name.bytes && named_index_found) return true;
        node=node->parent;
        if(!node) return true;
        if(node->ranges_state==ClockPropertyState::Unobserved) return false;
        if(node->ranges_state!=ClockPropertyState::Present) return true;
        index=0;
        slow=slow?slow->parent:nullptr;
        fast=fast&&fast->parent?fast->parent->parent:nullptr;
        if(slow && slow==fast) return false;
    }
    return true;
}
NativeClockFirmwareNamespace::Lookup NativeClockFirmwareNamespace::provider(const NativeClockFirmwareSpecifier &spec) const
{
    Lookup result{true,-517,nullptr}; // Exact source provider-list default.
    for(auto *p=providers_;p;p=p->next) {
        if(p->node!=spec.provider) continue;
        if(p->observed) {
            if(spec.argument_count!=1)return {false,0,nullptr};
            for(size_t i=0;i<p->observed_count;++i)if(p->observed[i].index==spec.arguments[0])
                return {true,0,p->observed[i].hardware};
            return {false,0,nullptr}; // An unobserved slot cannot become NULL, ENOENT, EINVAL or a successful peer.
        }
        if(p->kind==NativeClockProviderKind::Simple) result={true,0,p->hardware[0]};
        else {
            if(spec.argument_count!=1) return {false,0,nullptr};
            const uint32_t i=spec.arguments[0];
            if(p->kind==NativeClockProviderKind::Qcom) {
                if(i<p->count && p->hardware[i]) result={true,0,p->hardware[i]};
                else if(i>=p->regmap_count) result={true,-22,nullptr};
                else result={true,0,p->regmap[i]};
            } else if(i>=p->count) result={true,-22,nullptr};
            else result={true,0,p->hardware[i]};
        }
        if(!result.source_status) break;
    }
    return result;
}
NativeClockFirmwareNamespace::Lookup NativeClockFirmwareNamespace::legacy(
    const NativeClockFirmwareConsumer &consumer,const NativeClockRegistrationName &name) const
{
    if((consumer.device_id && !text(consumer.device_id,consumer.device_id_extent)) ||
       !text(name.bytes,name.extent)) return {false,0,nullptr};
    unsigned best=0;const unsigned possible=(consumer.device_id?2u:0u)+1u;Clkdev *chosen=nullptr;
    for(auto *p=clkdev_;p;p=p->next) {
        unsigned match=0;
        if(p->device) {if(!consumer.device_id || !equal(p->device,p->device_extent,consumer.device_id,consumer.device_id_extent)) continue;match+=2;}
        if(p->connection) {if(!equal(p->connection,p->connection_extent,name.bytes,name.extent)) continue;match+=1;}
        if(match>best) {chosen=p;if(match==possible)break;best=match;}
    }
    return chosen?Lookup{true,0,chosen->hardware}:Lookup{true,-2,nullptr};
}
NativeClockFirmwareNamespace::Lookup NativeClockFirmwareNamespace::lookup(const NativeClockFirmwareConsumer *consumer,
    const NativeClockRegistrationName &name,int32_t index) const
{
    if(!held()||retained_failure_||!consumer||!consumer->lifetime) return {false,0,nullptr};
    const NativeClockFirmwareSpecifier *spec=nullptr;bool found=false;
    if(!parse(*consumer,name,index,spec,found)) return {false,0,nullptr};
    if(found) return provider(*spec); // A provider error never takes clkdev fallback.
    if(name.bytes) return legacy(*consumer,name);
    return {true,-2,nullptr};
}
}
