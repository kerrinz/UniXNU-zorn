#include "ZornGen7PresentWake384.h"
#include <cassert>
#include <cstddef>
#include <vector>
namespace R { enum {ReadyChecks,Status,PublicationClosed}; }
constexpr unsigned NSEC_PER_MSEC=1, THREAD_UNINT=0, THREAD_WAITING=1, THREAD_AWAKENED=2;
using event_t=const void *;
constexpr auto THREAD_CONTINUE_NULL=nullptr;
struct Change {uint64_t ms; uint32_t copy, publication;};
std::vector<Change> changes;
size_t nextChange;
uint32_t publication, copied, admitted, out[2];
uint64_t now, deadline, reserve, armedUntil;
bool awakened, publishDuringArm;
void publish(bool copiedFrame);
uint64_t mach_absolute_time(){return now;}
void clock_interval_to_deadline(unsigned interval,unsigned,uint64_t *end){*end=now+interval;}
void advance(uint64_t until,bool interrupt){
    while(nextChange<changes.size() && changes[nextChange].ms<=until){
        auto c=changes[nextChange++];now=c.ms;publication=c.publication;
        bool updated=c.copy!=copied;
        copied=c.copy;publish(updated);
        if(interrupt && awakened)return;
    }
    now=until;
}
void IOSleep(unsigned ms){advance(now+ms,false);}
uint32_t ordinaryCopySnapshot474(){return copied;}
int assert_wait_deadline(event_t,unsigned,uint64_t end){
    armedUntil=end;awakened=false;
    if(publishDuringArm){publishDuringArm=false;++copied;publish(true);}
    return THREAD_WAITING;
}
void thread_wakeup(event_t){awakened=true;}
void thread_block(std::nullptr_t){advance(armedUntil,true);}
int current_thread(){return 1;}
void clear_wait(int,unsigned){awakened=true;}
// HOOKS
void publish(bool copiedFrame){
    struct {bool copied;} outcome298{copiedFrame};
    // SIGNAL
}
// old
// current
int main(){
    for(unsigned scenario=0;scenario<6;++scenario){
        for(auto run:{old,current}){
            now=0;deadline=10000;reserve=1000;out[0]=out[1]=admitted=nextChange=0;
            publication=1;copied=1;changes={};publishDuringArm=false;
            if(scenario==0 || scenario==4)changes={{17,2,1}};
            if(scenario==1)changes={{16,1,2}};
            if(scenario==2)deadline=1127;
            if(scenario==3 && run==current)publishDuringArm=true;
            if(scenario==3 && run==old)changes={{1,2,1}};
            if(scenario==5){deadline=200000;copied=0;}
            run(scenario==4);
            assert(!watchingOrdinaryCopies541);
            if(scenario==0)assert(admitted==2 && now==(run==old?250:17));
            if(scenario==1)assert(!admitted && out[R::Status]==R::PublicationClosed);
            if(scenario==2)assert(!admitted && now==(run==old?250:127));
            if(scenario==3)assert(admitted==2 && now==(run==old?250:0));
            if(scenario==4)assert(admitted==2 && now==250);
            if(scenario==5)assert(!admitted && now==87500);
        }
    }
}
