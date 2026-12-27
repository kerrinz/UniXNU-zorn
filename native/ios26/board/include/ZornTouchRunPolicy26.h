// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Explicit CPU read policy only. Neither a bus lease nor a thread/device ACK.
struct ZornTouchRunPolicy26 {
    bool continuous;
    uint32_t limit;
    constexpr bool valid() const {return continuous ? limit==0 : limit!=0;}
};
class ZornTouchReadBudget26 final {
    ZornTouchRunPolicy26 policy_;
    uint32_t remaining_;
public:
    explicit constexpr ZornTouchReadBudget26(ZornTouchRunPolicy26 p):policy_(p),remaining_(p.limit){}
    constexpr bool next(){
        if(!policy_.valid())return false;
        if(policy_.continuous)return true;
        if(!remaining_)return false;
        --remaining_;return true;
    }
};
