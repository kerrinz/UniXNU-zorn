/* SPDX-License-Identifier: MIT */
#include "ArmSmmu4KStreams.h"
#define FAULT (UINT32_C(2)<<16)
static int rd(const ZornSmmuSparse4KIo *io,size_t at,uint32_t *v,ZornSmmuSparse4KStreamResult *r)
{++r->reads;return io->read32(io->cookie,at,v);}
static int wr(const ZornSmmuSparse4KIo *io,size_t at,uint32_t v,ZornSmmuSparse4KStreamResult *r)
{++r->writes;return io->write32(io->cookie,at,v);}
static unsigned exids(uint32_t id){return (id>>8)&1;}
static uint32_t valid_smr(uint32_t id){return exids(id)?0:UINT32_C(1)<<31;}
static uint32_t valid_s2cr(uint32_t id){return exids(id)?1u<<10:0;}
static int valid(uint32_t id,uint32_t smr,uint32_t s2cr)
{return exids(id)?!!(s2cr&(1u<<10)):!!(smr&(UINT32_C(1)<<31));}
static ZornSmmuSparse4KStatus global(const ZornSmmuSparse4KIo *io,ZornSmmuSparse4KStreamResult *r)
{
    if(!io || !io->read32 || !io->write32 || !io->barrier || io->register_bytes<0xc04)return ZornSmmuSparse4KArgument;
    if(rd(io,0x20,&r->id0,r) || rd(io,0,&r->scr0,r) || rd(io,0x48,&r->global_fault,r))return ZornSmmuSparse4KIoError;
    if(!(r->id0&(1u<<27)) || !(r->id0&255) || 0xc00u+4*(r->id0&255)>io->register_bytes)return ZornSmmuSparse4KUnsupported;
    /* Real global enable (CLIENTPD clear), global fault reporting (GFRE/GFIE) and unmatched-stream fault
     * policy (USFCFG). Configuration-access fault reporting (GCFGFRE/GCFGFIE) is not required: Linux sets
     * it only in its own global reset, and firmware that owns sCR0 may leave it clear (an Adreno SMMU read
     * 0x002f0406). It reports bad register accesses, it does not change translation or bypass. */
    if((r->scr0&0x407)!=0x406 || !!(r->scr0&8)!=exids(r->id0))return ZornSmmuSparse4KStateMismatch;
    return r->global_fault?ZornSmmuSparse4KFault:ZornSmmuSparse4KSuccess;
}
static ZornSmmuSparse4KStatus scan(const ZornSmmuSparse4KIo *io,const ZornSmmuSparse4KStream *s,unsigned n,
    unsigned bank,unsigned attached,ZornSmmuSparse4KStreamResult *r)
{
    unsigned slots=r->id0&255;uint32_t sidmask=exids(r->id0)?0xffffu:(1u<<((r->id0>>9)&15))-1;
    for(unsigned i=0;i<n;++i) {
        if(s[i].slot>=slots || (s[i].sid&~sidmask))return ZornSmmuSparse4KArgument;
        for(unsigned j=0;j<i;++j)if(s[i].slot==s[j].slot || s[i].sid==s[j].sid)return ZornSmmuSparse4KOverlap;
    }
    r->streams_verified=0;
    for(unsigned slot=0;slot<slots;++slot) {
        uint32_t smr,s2cr;
        if(rd(io,0x800+4*slot,&smr,r) || rd(io,0xc00+4*slot,&s2cr,r))return ZornSmmuSparse4KIoError;
        unsigned own=n;
        for(unsigned i=0;i<n;++i)if(s[i].slot==slot){own=i;break;}
        if(own<n) {
            unsigned live=valid(r->id0,smr,s2cr);
            if(attached) {
                if(smr!=(valid_smr(r->id0)|s[own].sid) || s2cr!=(bank|valid_s2cr(r->id0)))return ZornSmmuSparse4KStateMismatch;
            } else if((s2cr&~valid_s2cr(r->id0))!=FAULT ||
                (live && smr!=(valid_smr(r->id0)|s[own].sid)))return ZornSmmuSparse4KBusy;
            ++r->streams_verified;
        } else if(valid(r->id0,smr,s2cr)) {
            if(!(s2cr&(3u<<16)) && (s2cr&255)==bank)return ZornSmmuSparse4KBusy;
            uint32_t mask=(smr>>16)&(exids(r->id0)?0xffffu:0x7fffu),id=smr&0xffff;
            for(unsigned i=0;i<n;++i)if(!((s[i].sid^id)&~mask&sidmask))return ZornSmmuSparse4KOverlap;
        }
    }
    return ZornSmmuSparse4KSuccess;
}
ZornSmmuSparse4KStatus ZornSmmuSparse4KCheckFaultedStreams(const ZornSmmuSparse4KIo *io,const ZornSmmuSparse4KStream *s,
    unsigned n,unsigned bank,ZornSmmuSparse4KStreamResult *r)
{
    if(!r)return ZornSmmuSparse4KArgument;
    *r=(ZornSmmuSparse4KStreamResult){0};r->must_retain_resources=1;
    if(!s || !n || n>8 || bank>255)return ZornSmmuSparse4KArgument;
    ZornSmmuSparse4KStatus status=global(io,r);if(status)return status;
    return scan(io,s,n,bank,0,r);
}
static int quarantine(const ZornSmmuSparse4KIo *io,const ZornSmmuSparse4KStreamState *state,unsigned count,ZornSmmuSparse4KStreamResult *r)
{
    r->streams_faulted=0;int failed=0;
    for(unsigned i=0;i<count;++i) {
        size_t at=0xc00+4*state->streams[i].slot;uint32_t value;
        /* First stop translation. Only after confirmed FAULT may we restore
         * the exact owned SID and make EXIDS matching valid again. This also
         * handles an indeterminate/failed SMR publication without activating
         * an old or corrupted SID from an initially invalid slot. */
        size_t smr=0x800+4*state->streams[i].slot;
        uint32_t match=valid_smr(state->id0)|state->streams[i].sid;
        if(wr(io,at,FAULT,r) || io->barrier(io->cookie) || rd(io,at,&value,r) || value!=FAULT ||
            wr(io,smr,match,r) || io->barrier(io->cookie) || rd(io,smr,&value,r) || value!=match ||
            wr(io,at,FAULT|valid_s2cr(state->id0),r) || io->barrier(io->cookie) ||
            rd(io,at,&value,r) || value!=(FAULT|valid_s2cr(state->id0)))failed=1;
        else ++r->streams_faulted;
    }
    return failed;
}
static ZornSmmuSparse4KStatus observe(const ZornSmmuSparse4KIo *io,const ZornSmmuSparse4KStreamState *s,
    const ZornSmmuSparse4KContextConfig *c,ZornSmmuSparse4KStreamResult *r)
{
    ZornSmmuSparse4KStatus status=global(io,r);if(status)return status;
    if(r->id0!=s->id0 || r->scr0!=s->scr0)return ZornSmmuSparse4KStateMismatch;
    status=ZornSmmuSparse4KObserveOwnedContext(io,s->bank,c,&r->context);if(status)return status;
    status=scan(io,s->streams,s->count,s->bank,1,r);if(status)return status;
    return io->barrier(io->cookie)?ZornSmmuSparse4KIoError:ZornSmmuSparse4KSuccess;
}
ZornSmmuSparse4KStatus ZornSmmuSparse4KObserveStreams(const ZornSmmuSparse4KIo *io,const ZornSmmuSparse4KStreamState *s,
    const ZornSmmuSparse4KContextConfig *c,ZornSmmuSparse4KStreamResult *r)
{
    if(!r)return ZornSmmuSparse4KArgument;
    *r=(ZornSmmuSparse4KStreamResult){0};r->must_retain_resources=1;
    if(!s || !s->attached || s->poisoned || !s->count || s->count>8)return ZornSmmuSparse4KArgument;
    return observe(io,s,c,r);
}
ZornSmmuSparse4KStatus ZornSmmuSparse4KObserveOwnedStreams(const ZornSmmuSparse4KIo *io,const ZornSmmuSparse4KStreamState *s,
    const ZornSmmuSparse4KContextConfig *c,ZornSmmuSparse4KStreamResult *r)
{
    if(!r)return ZornSmmuSparse4KArgument;
    *r=(ZornSmmuSparse4KStreamResult){0};r->must_retain_resources=1;
    if(!s || !s->attached || s->poisoned || !s->count || s->count>8)return ZornSmmuSparse4KArgument;
    ZornSmmuSparse4KStatus status=global(io,r);if(status)return status;
    if(r->id0!=s->id0 || r->scr0!=s->scr0)return ZornSmmuSparse4KStateMismatch;
    status=ZornSmmuSparse4KObserveOwnedContext(io,s->bank,c,&r->context);if(status)return status;
    for(unsigned i=0;i<s->count;++i) {
        uint32_t smr,s2cr;
        if(rd(io,0x800+4*s->streams[i].slot,&smr,r) || rd(io,0xc00+4*s->streams[i].slot,&s2cr,r))return ZornSmmuSparse4KIoError;
        if(smr!=(valid_smr(r->id0)|s->streams[i].sid) || s2cr!=(s->bank|valid_s2cr(r->id0)))return ZornSmmuSparse4KStateMismatch;
        ++r->streams_verified;
    }
    return io->barrier(io->cookie)?ZornSmmuSparse4KIoError:ZornSmmuSparse4KSuccess;
}
ZornSmmuSparse4KStatus ZornSmmuSparse4KAttachStreams(const ZornSmmuSparse4KIo *io,ZornSmmuSparse4KStreamState *state,
    const ZornSmmuSparse4KStream *s,unsigned n,unsigned bank,const ZornSmmuSparse4KContextConfig *c,ZornSmmuSparse4KStreamResult *r)
{
    if(!r)return ZornSmmuSparse4KArgument;
    *r=(ZornSmmuSparse4KStreamResult){0};r->must_retain_resources=1;
    if(!state || !s || !n || n>8 || bank>255)return ZornSmmuSparse4KArgument;
    if(state->attempted || state->attached || state->poisoned)return ZornSmmuSparse4KBusy;
    r->phase=1;ZornSmmuSparse4KStatus status=global(io,r);if(status)return status;
    status=ZornSmmuSparse4KObserveOwnedContext(io,bank,c,&r->context);if(status)return status;
    status=scan(io,s,n,bank,0,r);if(status)return status;
    state->attempted=1;state->id0=r->id0;state->scr0=r->scr0;state->count=n;state->bank=bank;
    for(unsigned i=0;i<n;++i)state->streams[i]=s[i];
    unsigned touched=0;r->phase=2;
    for(unsigned i=0;i<n;++i) {
        uint32_t value;size_t smr=0x800+4*s[i].slot,s2cr=0xc00+4*s[i].slot;
        touched=i+1;
        /* In EXIDS mode make this leased slot invalid until its new SID is
         * installed. All masters are quiesced, and unmatched SIDs fault. */
        if(wr(io,s2cr,bank,r) || io->barrier(io->cookie) || rd(io,s2cr,&value,r)) {status=ZornSmmuSparse4KIoError;goto failed;}
        if(value!=bank){status=ZornSmmuSparse4KStateMismatch;goto failed;}
        if(wr(io,smr,valid_smr(r->id0)|s[i].sid,r) || io->barrier(io->cookie) || rd(io,smr,&value,r)) {status=ZornSmmuSparse4KIoError;goto failed;}
        if(value!=(valid_smr(r->id0)|s[i].sid)){status=ZornSmmuSparse4KStateMismatch;goto failed;}
        if(exids(r->id0) && (wr(io,s2cr,bank|valid_s2cr(r->id0),r) || io->barrier(io->cookie))) {status=ZornSmmuSparse4KIoError;goto failed;}
    }
    r->phase=3;status=observe(io,state,c,r);if(status)goto failed;
    state->attached=1;r->phase=4;return ZornSmmuSparse4KSuccess;
failed:
    state->poisoned=1;state->attached=0;r->phase=5;
    (void)quarantine(io,state,touched,r);return status;
}
ZornSmmuSparse4KStatus ZornSmmuSparse4KFaultStreams(const ZornSmmuSparse4KIo *io,ZornSmmuSparse4KStreamState *s,ZornSmmuSparse4KStreamResult *r)
{
    if(!r)return ZornSmmuSparse4KArgument;
    *r=(ZornSmmuSparse4KStreamResult){0};r->must_retain_resources=1;
    if(!s || !s->attached || s->poisoned || !s->count || s->count>8)return ZornSmmuSparse4KArgument;
    ZornSmmuSparse4KStatus status=global(io,r);if(status)return status;
    if(r->id0!=s->id0 || r->scr0!=s->scr0)return ZornSmmuSparse4KStateMismatch;
    status=scan(io,s->streams,s->count,s->bank,1,r);if(status)return status;
    r->phase=6;
    if(quarantine(io,s,s->count,r)){s->poisoned=1;s->attached=0;return ZornSmmuSparse4KIoError;}
    s->attached=0;r->phase=7;return ZornSmmuSparse4KSuccess;
}
