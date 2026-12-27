/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
namespace ZornGen7HostBandwidth26 {
// Exact pinned Gen7.9.1 source fields and existing HFI property identifier.
// Arithmetic inputs only,not an observed topology or a capability grant.
constexpr uint32_t sourceChannels=4,sourceAcvVote=4,abProperty=122;
inline uint32_t freshAverageMbps(uint32_t sourceIbKbps){return 25u*sourceIbKbps/100000u;}
inline bool encodeAb(bool actualSupported,uint32_t sourceAbMbps,uint32_t sourceLastDdrKbps,uint32_t &encoded)
{
    if(!actualSupported || sourceAbMbps==0xffffu){encoded=0xffff0000u;return true;}
    // Source's u32 max_bw must be representable for the admitted table. This
    // is not a fabricated huge table/provider case or an alternate unit.
    if(!sourceLastDdrKbps || sourceLastDdrKbps>UINT32_MAX/sourceChannels)return false;
    const uint32_t maxBw=sourceLastDdrKbps*sourceChannels,maxAb=maxBw/1000u;
    if(!maxAb)return false;
    uint16_t vote=0;
    if(sourceAbMbps>=maxAb)vote=0xfffeu;
    else vote=uint16_t((uint64_t(sourceAbMbps)*1000u*(1u<<16))/maxBw);
    if(sourceAbMbps && !vote)vote=1;
    encoded=(uint32_t(vote)<<16)|(1u<<8);return true;
}
}
