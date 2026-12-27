// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ArmSmmu4KProgram.h"
#include "sparse/ArmSmmu4KProgram.h"
class ZornGen7SmmuDomain26;
// Embedded in the pinned domain, over its real retained atomic views. Never a
// wire/getter/reconstructed device object. The source reservation and actual
// access authority are established independently before Domain can bind it.
class ZornGen7SmmuProgramIo26 final {
public:
    ZornGen7SmmuProgramIo26()=default;
    ZornGen7SmmuProgramIo26(const ZornGen7SmmuProgramIo26 &)=delete;
    ZornGen7SmmuProgramIo26 &operator=(const ZornGen7SmmuProgramIo26 &)=delete;
private:
    friend class ZornGen7SmmuDomain26;
    bool bind(const ArmSmmu4KIo &actualGlobal,const ArmSmmu4KIo &actualContext,
        size_t actualGr1,size_t actualContextOffset,unsigned actualBank,
        uint32_t actualId0,uint32_t actualId1,uint32_t actualId2,const volatile uint32_t &actualFaultLatch);
    enum class Route {Denied,Global,Context};
    Route route(size_t,unsigned,bool,size_t &) const;
    static int read32(void *,size_t,uint32_t *);
    static int read64(void *,size_t,uint64_t *);
    static int write32(void *,size_t,uint32_t);
    static int write64(void *,size_t,uint64_t);
    static int barrier(void *);
    ArmSmmu4KIo global_{},context_{};
    ZornSmmuSparse4KIo io_{};
    size_t gr1_=0,context_offset_=0;
    unsigned bank_=0;uint32_t ids_[3]{};bool bound_=false;
    const volatile uint32_t *fault_latch_=nullptr;
};
