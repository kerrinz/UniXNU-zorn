// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
// Pure bounded-count union complement,no addresses/resources or allocation.
// Units are chosen by the caller. No sort/order/non-overlap assumption.
struct ZornCountInterval26 {uint64_t begin,length;};
static inline bool ZornLargestCountWindow26(uint64_t total,uint64_t first,
    const ZornCountInterval26 *ranges,size_t count,uint64_t &start,uint64_t &length)
{
    if(first>=total || (count && !ranges))return false;
    for(size_t i=0;i<count;++i)if(!ranges[i].length || ranges[i].begin>=total ||
        ranges[i].length>total-ranges[i].begin)return false;
    uint64_t cursor=first,bestStart=0,bestLength=0;
    while(cursor<total){
        uint64_t coveringEnd=cursor,nextStart=total;
        for(size_t i=0;i<count;++i){const auto &range=ranges[i];
            const uint64_t end=range.begin+range.length;
            if(end<=cursor)continue;
            if(range.begin<=cursor){if(end>coveringEnd)coveringEnd=end;}
            else if(range.begin<nextStart)nextStart=range.begin;
        }
        if(coveringEnd>cursor){cursor=coveringEnd;continue;}
        const uint64_t gap=nextStart-cursor;
        if(gap>bestLength){bestStart=cursor;bestLength=gap;}
        cursor=nextStart;
    }
    if(!bestLength)return false;start=bestStart;length=bestLength;return true;
}
