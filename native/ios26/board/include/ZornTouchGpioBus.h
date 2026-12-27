// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// K80 bus implementation with GPIO mappings borrowed from the iOS26 board owner.
// Inclusion does not acquire GPIOs; the board owner supplies the actual handoff
// and remains responsible for prepare/restore and producer serialization.
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include "ZornTouchHandoff.h"
#include "ZornFt3683Wire.h"
struct ZornTouchIdBus {
    IOMemoryMap *maps[6]={};
    uintptr_t pins[6]={};uint32_t cfg[6]={},io[6]={};bool changed=false;
    uint32_t gpi[8]={};unsigned failure=0;
    unsigned cooperateEvery=0;
    __attribute__((noinline)) void afterByte(unsigned bytes) {
        if(cooperateEvery && bytes%cooperateEvery==0)IOSleep(1);
    }
    uint32_t read(unsigned i,unsigned offset) {
        uint32_t value=*reinterpret_cast<volatile uint32_t *>(pins[i]+offset);
        __asm__ volatile("dmb oshld" ::: "memory");return value;
    }
    void write(unsigned i,unsigned offset,uint32_t value) {
        if(i>=6 || (offset!=0 && offset!=4) || !pins[i])panic("zorn touch GPIO boundary");
        *reinterpret_cast<volatile uint32_t *>(pins[i]+offset)=value;
        __asm__ volatile("dsb osh" ::: "memory");
    }
    void set(unsigned i,unsigned value) {
        if(i!=1 && i!=2 && i!=3 && i!=4)panic("zorn touch output boundary");
        write(i,4,(read(i,4)&~2u)|(value?2u:0));
    }
    unsigned sample(){return read(0,4)&1;}
    void delay(unsigned us){
        // Sub-millisecond bit timing must not block the CPU0 thread for every
        // GPIO edge. Long reset/sample waits retain the scheduler's delay.
        if(us>1000){IODelay(us);return;}
        uint64_t start=0,now=0,hz=0;
        __asm__ volatile("mrs %0,cntfrq_el0\n\tisb\n\tmrs %1,cntpct_el0":"=r"(hz),"=r"(start));
        if(!hz || hz>1000000000)panic("zorn touch counter frequency");
        uint64_t ticks=(hz*us+999999)/1000000;
        do {__asm__ volatile("isb\n\tmrs %0,cntpct_el0":"=r"(now));}while(now-start<ticks);
    }
    bool transfer(const uint8_t *tx,uint8_t *rx,unsigned n){return ZornFt::transfer(*this,tx,rx,n);}
    // Only AP dynamic GPI instances2/3 from the live FDT are inspected. Never
    // reset an engine or steal an active DMA channel. No GPI writes exist.
    bool idleGpi() {
        unsigned at=0;
        for(unsigned instance=2;instance<=3;++instance) {
            uint32_t pa=0xa00000+0x10000+0x4000*instance;
            IODeviceMemory *m=IODeviceMemory::withRange(pa,4096);
            IOMemoryMap *map=m?m->map():nullptr;
            bool ok=map && map->getPhysicalAddress()==pa && map->getLength()==4096;
            if(ok)for(unsigned channel=0;channel<2;++channel) {
                uintptr_t base=map->getVirtualAddress()+channel*0x80;
                uint32_t config=*reinterpret_cast<volatile uint32_t *>(base);
                uint32_t scratch=*reinterpret_cast<volatile uint32_t *>(base+0x60);
                __asm__ volatile("dmb oshld" ::: "memory");
                gpi[at++]=config;gpi[at++]=scratch;
                if(!ZornFt::gpiIdle(config,scratch))ok=false;
            }
            OSSafeReleaseNULL(map);OSSafeReleaseNULL(m);if(!ok)return false;
        }
        return true;
    }
    static bool engineQuiescent(const ZornTouch::Snapshot &s) {
        return !s.result && ((s.se[0] >> 8) & 255) == 1 && !(s.se[2] & 0x1001) &&
            !(s.se[4] & 0xfffffff) && !(s.se[5] & 0x1ffffff) && !(s.se[6] & 3);
    }
    unsigned prepare(const ZornTouch::Snapshot &s,IOMemoryMap *const (&capturedGpio)[6]) {
        if(!engineQuiescent(s))return failure=10;
        if(!idleGpi())return failure=11;
        for(unsigned i=0;i<6;++i) {
            uint32_t pa=0xf100000+ZornTouch::pins[i]*0x1000;
            auto *map=capturedGpio[i];
            if(!map || map->getPhysicalAddress()!=pa || map->getLength()!=4096)return failure=12;
            const uintptr_t base=map->getVirtualAddress();
            if(!base || (base&3u) || base>UINTPTR_MAX-7u)return failure=12;
            map->retain();maps[i]=map;pins[i]=base;
            cfg[i]=read(i,0);io[i]=read(i,4);
            if(cfg[i]!=s.config[i] || !ZornFt::pinOwned(cfg[i]))return failure=13;
        }
        changed=true;
        // Set output latches before directions: mode0 clock, inactive CS, reset low.
        set(1,1);set(2,0);set(3,1);set(4,0);
        for(unsigned i=0;i<6;++i) {
            uint32_t desired=ZornFt::gpioConfig(i,cfg[i]);
            write(i,0,desired);if(read(i,0)!=desired)return failure=14;
        }
        delay(10000);set(4,1);delay(200000);
        return 0;
    }
    bool restore() {
        bool ok=true;
        if(changed) {
            set(3,1);set(2,0);
            for(unsigned i=0;i<6;++i) {
                if(i!=0 && i!=5){write(i,4,io[i]);if((read(i,4)&2)!=(io[i]&2))ok=false;}
                write(i,0,cfg[i]);if(read(i,0)!=cfg[i])ok=false;
            }
            changed=false;
        }
        for(unsigned i=0;i<6;++i){OSSafeReleaseNULL(maps[i]);pins[i]=0;}
        return ok;
    }
};
