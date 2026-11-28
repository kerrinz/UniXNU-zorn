// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornUiScenePlan269.h"
namespace ZornUiListScroll276 {
enum : uint32_t { X=16384,StartY=24576,EndY=12288,ReadyMs=1000,BudgetMs=3000 };
// Actual275 full camera leaves these endpoints inside the display,away from
// its bottom Home edge. Future Settings list/scroll response needs observation.
// The original269 loop owns timing,readiness,dispatch failures and final lift.
template<class Backend> struct Mapped {
    Backend &io;
    uint64_t nowMs(){return io.nowMs();}
    bool ready(){return io.ready();}
    void sleepMs(uint32_t ms){io.sleepMs(ms);}
    uint32_t send(const ZornContacts::Frame &original){
        auto frame=original;
        if(frame.count==1 && frame.points[0].x==ZornUiScene269::X &&
           frame.points[0].y<=ZornUiScene269::StartY && frame.points[0].y>=ZornUiScene269::EndY &&
           frame.points[0].id==ZornUiScene269::Identity){auto &p=frame.points[0];
            p.x=X;p.y=uint16_t(StartY-(uint64_t(ZornUiScene269::StartY-p.y)*(StartY-EndY))/(ZornUiScene269::StartY-ZornUiScene269::EndY));}
        return io.send(frame);
    }
};
template<class Backend> ZornUiScene269::Result run(Backend &io){
    Mapped<Backend> mapped{io};return ZornUiScene269::runWithLimits(mapped,ReadyMs,BudgetMs);
}
}
