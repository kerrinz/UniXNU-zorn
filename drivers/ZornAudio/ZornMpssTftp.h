// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>

// QRTR service 4096. RFC 1350/2347 plus Qualcomm seek, rsize, wsize.
// Path mapping and separate transfer ports follow FuxiModemTftp and
// hakios board/mpss.c. A single worker owns the transfers and scratch.
namespace ZornMpss {
struct Tftp {
    static constexpr unsigned portBase=0x4200, slots=4, capacity=1u<<20, limit=capacity*slots, blockMax=7680;
    struct Transfer {
        uint32_t local, peer, block, start, length, sent, window, acknowledged;
        bool write, ram, last;
        unsigned file;
        char path[192];
    } transfers[slots];
    uint8_t *ram;
    struct File { char name[192]; uint32_t used; bool exists; } files[slots];
    unsigned error, phase, kind;
    unsigned reads, writes, refused, finished, options, selectedBytes, selectedBlock;
    unsigned requestedWindow, retries, unexpected, failedSend;
    // fat_read walks from the first cluster on every call. Coalesce
    // sequential blocks within the requested range on this single worker.
    static constexpr unsigned aheadBytes=128u<<10;
    uint8_t ahead[aheadBytes];
    unsigned aheadPort, aheadStart, aheadLength, fills, blocks, peerEnds, peerErrors;
    bool (*firmware)(const char *,uint32_t,uint8_t *,uint32_t,uint32_t *);
    // tqftpserv opens a new QRTR port for each request. Keep the RAM
    // slot count independent from the transfer ID. An old ACK from the
    // same peer must not advance the next request on a recycled slot.
    static constexpr unsigned portCount=256;
    unsigned generation;
    static bool port(uint32_t p) { return p>=portBase && p<portBase+portCount; }
    static unsigned slot(uint32_t p) { return (p-portBase)%slots; }
    static bool prefix(const char *p,const char *s) {
        while (*s) if (*p++ != *s++) return false;
        return true;
    }
    static bool equal(const char *p,const char *s) {
        while (*s) if (*p++ != *s++) return false;
        return !*p;
    }
    static bool mapPath(const char *name,char *dest) {
        const char *prefixes[]={"/readonly/firmware/image/","/readonly/vendor/firmware_mnt/image/",
                                "/readonly/vendor/firmware/","/readonly/firmware/"};
        for (auto pre : prefixes) {
            if (!prefix(name,pre)) continue;
            while (*pre++) ++name;
            if (!prefix(name,"modem_pr/") && !prefix(name,"mcfg/")) return false;
            __builtin_memcpy(dest,"image/",6);
            unsigned n=6;
            for (;*name;++name) {
                const char c=*name;
                if (n>=191 || (c=='.' && name[1]=='.') ||
                    !((c>='A'&&c<='Z') || (c>='a'&&c<='z') || (c>='0'&&c<='9') ||
                      c=='_' || c=='-' || c=='.' || c=='/')) return false;
                dest[n++]=c;
            }
            dest[n]=0;
            return true;
        }
        return false;
    }
    template<class Send>
    bool handle(uint32_t local,uint32_t peer,const uint8_t *p,unsigned n,Send send) {
        if (!ram || !peer || n<4 || p[0]) return false;
        auto fail=[&](unsigned code) {
            ++refused; error=code;
            const uint8_t err[]={0,5,0,uint8_t(code),0};
            return send(local,err,sizeof err);
        };
        Transfer *t=nullptr;
        error=kind=options=selectedBytes=selectedBlock=0;
        phase=1;
        if (port(local)) {
            t=&transfers[slot(local)];
            if (local!=t->local || peer!=t->peer) return false;
            if (p[1]==5) {
                if (!p[2] && p[3]==9) ++peerEnds;
                else ++peerErrors;
                *t={};
                return true;
            }
            const unsigned seq=(p[2]<<8)|p[3];
            if (t->write) {
                if (p[1]!=3 || n-4>t->block || !seq) return fail(4);
                if (seq==t->sent+1 && !t->last) {
                    auto &f=files[t->file];
                    if (n-4>capacity-t->start) return fail(3);
                    __builtin_memcpy(ram+capacity*t->file+t->start,p+4,n-4);
                    t->start+=n-4;
                    if (f.used<t->start) f.used=t->start;
                    t->sent=seq;
                    if (n-4<t->block) { f.exists=t->last=true; ++finished; }
                } else if (seq!=t->sent) return fail(4);
                const uint8_t ack[]={0,4,p[2],p[3]};
                return send(local,ack,4);
            }
            if (p[1]!=4 || n!=4 || seq>t->sent || seq<t->acknowledged) {
                ++unexpected;
                return false;
            }
            if (t->last && seq==t->sent) { *t={}; ++finished; return true; }
            // RFC 7440. Restart the window at the last acknowledged block
            // on a duplicate ACK or on a gap reported by the peer.
            if (seq!=t->sent) ++retries;
            t->acknowledged=t->sent=seq;
            t->last=false;
        } else {
            if (p[1]!=1 && p[1]!=2) return false;
            phase=2;
            unsigned pos=2;
            auto field=[&]() -> const char * {
                unsigned begin=pos;
                while (pos<n && p[pos]) ++pos;
                if (pos>=n || pos==begin) return nullptr;
                ++pos;
                return reinterpret_cast<const char *>(p+begin);
            };
            const char *name=field(), *mode=field();
            if (!name || !mode || (!equal(mode,"octet") && !equal(mode,"OCTET"))) return fail(4);
            Transfer next={};
            next.peer=peer;
            next.write=p[1]==2;
            phase=3;
            next.ram=prefix(name,"/readwrite/") || prefix(name,"/only/");
            // Only coarse path classes leave the controller.
            kind=next.ram ? (equal(name,"/readwrite/mcfg.tmp") ? 2 : 1) : 0;
            unsigned len=0;
            if (next.ram) {
                for (; name[len]; ++len) {
                    if (len>=sizeof(files[0].name)-1 || (name[len]=='.' && name[len+1]=='.') ||
                        name[len]<' ' || name[len]=='\\') return fail(2);
                }
                if (name[len-1]=='/') return fail(2);
                next.file=slots;
                for (unsigned j=0;j<slots;++j) {
                    if (equal(files[j].name,name)) { next.file=j; break; }
                    if (next.file==slots && !files[j].name[0]) next.file=j;
                }
                if (next.file==slots) return fail(3);
            }
            next.block=512;
            next.window=1;
            requestedWindow=0;
            if (next.write && !next.ram) return fail(2);
            if (!next.ram && !mapPath(name,next.path)) return fail(1);
            if (!next.ram) kind=prefix(next.path,"image/modem_pr/so/") ? 3 :
                prefix(next.path,"image/modem_pr/mcfg/configs/mcfg_sw/") ? 4 :
                prefix(next.path,"image/modem_pr/mcfg/configs/mcfg_hw/") ? 6 :
                prefix(next.path,"image/modem_pr/mcfg/") ? 7 :
                prefix(next.path,"image/mcfg/") ? 8 : 5;
            if (next.ram && prefix(name,"/readwrite/ota_firewall/")) kind=9;
            bool tsize=false,unlink=false,seek=false,blk=false,win=false;
            unsigned rsize=0,timeout=0;
            phase=4;
            while (pos<n) {
                if (!p[pos]) {
                    while (pos<n) if (p[pos++]) return fail(4);
                    break;
                }
                const char *key=field(), *v=field();
                if (!key || !v) return fail(4);
                unsigned value=0;
                while (*v) {
                    if (*v<'0'||*v>'9'||value>(UINT32_MAX-unsigned(*v-'0'))/10) return fail(4);
                    value=value*10+unsigned(*v++-'0');
                }
                if (equal(key,"blksize")) {
                    if (value<8) return fail(4);
                    next.block=value>blockMax?blockMax:value;
                    blk=true;
                } else if (equal(key,"seek")) { next.start=value; seek=true; }
                else if (equal(key,"wsize")) {
                    win=true;
                    requestedWindow=value;
                    if (!next.write && value) next.window=value>4 ? 4 : value;
                }
                else if (equal(key,"rsize")) rsize=value;
                else if (equal(key,"tsize")) tsize=true;
                else if (equal(key,"timeoutms")) timeout=value;
                else if (equal(key,"unlink")) unlink=true;
            }
            phase=5;
            options=unsigned(tsize) | (unsigned(seek)<<1) | (unsigned(!!rsize)<<2) |
                    (unsigned(win)<<3) | (unsigned(unlink)<<4);
            selectedBlock=next.block;
            auto &f=files[next.file];
            unsigned size=f.used;
            if (next.write) {
                if (next.start>f.used) return fail(3);
            } else {
                if (unlink || (next.ram ? !f.exists : !firmware || !firmware(next.path,0,nullptr,0,&size)))
                    return fail(1);
                if (next.start>size) return fail(4);
                next.length=size-next.start;
                if (rsize && rsize<next.length) next.length=rsize;
                if (!next.ram) selectedBytes=next.length;
                if (next.length/next.block>=65535) return fail(3);
            }
            for (auto &entry:transfers) {
                if (entry.peer==peer) { t=&entry; break; }
                if (!t && (!entry.peer || entry.last)) t=&entry;
            }
            if (!t) return fail(0);
            local=portBase+unsigned(t-transfers)+slots*(generation++%(portCount/slots));
            next.local=local;
            if (aheadPort==local || aheadPort==t->local) aheadLength=0;
            *t=next;
            if (t->write) {
                ++writes;
                if (unlink || !seek) {
                    __builtin_memset(ram+capacity*t->file,0,f.used);
                    f={};
                }
                if (!unlink) __builtin_memcpy(f.name,name,len+1);
            } else ++reads;
            uint8_t ack[160]={0,6};
            unsigned at=2;
            auto option=[&](const char *k,unsigned value) {
                while (*k) ack[at++]=*k++;
                ++at;
                unsigned first=at;
                do { ack[at++]=uint8_t('0'+value%10); value/=10; } while(value);
                for (unsigned j=at-1;first<j;++first,--j) {
                    auto tmp=ack[first];ack[first]=ack[j];ack[j]=tmp;
                }
                ++at;
            };
            if (blk) option("blksize",t->block);
            if (timeout) option("timeoutms",timeout);
            if (tsize && !t->write) option("tsize",size);
            if (win) option("wsize",t->window);
            if (rsize) option("rsize",rsize);
            if (seek) option("seek",next.start);
            if (unlink) { option("unlink",1); *t={}; }
            if (at>2) return send(local,ack,at);
            if (t->write) { ack[1]=4; return send(local,ack,4); }
        }
        for (unsigned j=0;j<t->window;++j) {
            const unsigned off=t->sent*t->block;
            if (off>t->length) return fail(4);
            unsigned count=t->length-off;
            if (count>t->block) count=t->block;
            const unsigned index=t->start+off;
            if (t->ram) {
                const auto &f=files[t->file];
                if (!f.exists || index>f.used || count>f.used-index) return fail(1);
                __builtin_memcpy(payload+4,ram+capacity*t->file+index,count);
            } else if (count) {
                if (aheadPort!=local || index<aheadStart || index-aheadStart>aheadLength ||
                    count>aheadLength-(index-aheadStart)) {
                    aheadLength=0;
                    const unsigned bytes=t->length-off<aheadBytes ? t->length-off : aheadBytes;
                    if (!firmware(t->path,index,ahead,bytes,nullptr)) return fail(1);
                    aheadPort=local;
                    aheadStart=index;
                    aheadLength=bytes;
                    ++fills;
                }
                __builtin_memcpy(payload+4,ahead+(index-aheadStart),count);
                ++blocks;
            }
            const unsigned seq=t->sent+1;
            payload[0]=0;payload[1]=3;payload[2]=uint8_t(seq>>8);payload[3]=uint8_t(seq);
            if (!send(local,payload,count+4)) { ++failedSend; return false; }
            t->sent=seq;
            t->last=count<t->block;
            if (t->last) break;
        }
        return true;
    }
    uint8_t payload[blockMax+4];
};
}
