#!/usr/bin/env python3
"""Compare default269 behavior and exercise the actual276 mapped list swipe."""
import argparse,hashlib,json,os,subprocess
from pathlib import Path
CODE=r'''
#include "ZornUiListScroll276.h"
#include <cassert>
#include <vector>
#include <cstdio>
struct Backend {
 uint64_t now=0,readyAt=0;unsigned sends=0,readyCalls=0,fail=0,slowSend=0,loseAfter=0;bool slowReady=false;
 std::vector<ZornContacts::Frame> frames;
 uint64_t nowMs(){return now;}void sleepMs(unsigned n){assert(n<=250);now+=n;}
 bool ready(){++readyCalls;if(slowReady){now+=32000;return true;}return now>=readyAt&&(!loseAfter||sends<loseAfter);}
 unsigned send(const ZornContacts::Frame &f){frames.push_back(f);++sends;if(sends==slowSend)now+=32000;return sends==fail?7:0;}
};
static bool same(const ZornContacts::Frame &a,const ZornContacts::Frame &b){if(a.count!=b.count)return false;for(unsigned i=0;i<a.count;++i)if(a.points[i].id!=b.points[i].id||a.points[i].x!=b.points[i].x||a.points[i].y!=b.points[i].y||a.points[i].strength!=b.points[i].strength)return false;return true;}
int main(){Backend base,reference;auto a=ZornUiScene269::run(base);auto b=ZornUiOriginal269::run(reference);assert(unsigned(a.outcome)==unsigned(b.outcome)&&a.elapsedMs==1020&&base.now==reference.now&&base.sends==18&&base.frames.size()==reference.frames.size());for(unsigned i=0;i<base.frames.size();++i)assert(same(base.frames[i],reference.frames[i]));
 Backend list;auto r=ZornUiListScroll276::run(list);assert(r.outcome==ZornUiScene269::Outcome::Complete&&r.attempted==17&&r.returned==17&&r.liftAttempted==1&&!r.liftRaw&&list.sends==18&&list.now==1020);
 for(unsigned i=0;i<17;++i){auto expected=reference.frames[i];expected.points[0].x=16384;expected.points[0].y=uint16_t(24576-(uint64_t(32112-expected.points[0].y)*12288)/23920);assert(same(expected,list.frames[i]));assert(list.frames[i].points[0].y>=12288&&list.frames[i].points[0].y<=24576);if(i)assert(list.frames[i].points[0].y<=list.frames[i-1].points[0].y);}
 assert(list.frames.front().points[0].y==24576&&list.frames[8].points[0].y==18432&&list.frames[16].points[0].y==12288&&!list.frames.back().count);
 for(unsigned n=1;n<=18;++n){Backend x;x.fail=n;r=ZornUiListScroll276::run(x);assert(r.outcome==ZornUiScene269::Outcome::Dispatch&&x.sends<=(n==18?n:n+1)&&!x.frames.back().count&&r.liftAttempted);}
 for(unsigned n=1;n<=18;++n){Backend x;x.slowSend=n;r=ZornUiListScroll276::run(x);assert(r.outcome==ZornUiScene269::Outcome::Deadline&&x.sends<=(n==18?n:n+1)&&!x.frames.back().count&&r.liftAttempted);}
 for(unsigned n=1;n<=16;++n){Backend x;x.loseAfter=n;r=ZornUiListScroll276::run(x);assert(r.outcome==ZornUiScene269::Outcome::NoClient&&r.liftAttempted&&!x.frames.back().count);}
 Backend late;late.readyAt=1000;r=ZornUiListScroll276::run(late);assert(r.outcome==ZornUiScene269::Outcome::NoClient&&r.polls==4&&!late.sends&&late.now==1000);
 Backend delayed;delayed.readyAt=750;r=ZornUiListScroll276::run(delayed);assert(r.outcome==ZornUiScene269::Outcome::Complete&&delayed.now==1770);
 Backend slow;slow.slowReady=true;r=ZornUiListScroll276::run(slow);assert(r.outcome==ZornUiScene269::Outcome::Deadline&&!slow.sends);
 for(auto limits:std::vector<std::pair<unsigned,unsigned>>{{0,3000},{1000,0},{30001,32000},{1000,500},{1000,32001}}){Backend x;r=ZornUiScene269::runWithLimits(x,limits.first,limits.second);assert(r.outcome==ZornUiScene269::Outcome::NoClient&&!x.sends&&!x.readyCalls);}
 Backend oldLift,newLift;oldLift.slowSend=newLift.slowSend=18;auto old=ZornUiOriginal269::run(oldLift);auto fixed=ZornUiScene269::run(newLift);assert(unsigned(old.outcome)==0&&fixed.outcome==ZornUiScene269::Outcome::Deadline&&oldLift.sends==newLift.sends&&oldLift.now==newLift.now);
 Backend raw;raw.fail=1;ZornUiListScroll276::Mapped<Backend> adapter{raw};ZornContacts::Frame foreign{};foreign.count=1;foreign.points[0].x=0;foreign.points[0].y=32767;foreign.points[0].id=7;assert(adapter.send(foreign)==7&&same(raw.frames[0],foreign));
 puts("PASS276 unchanged269 default nominal frames/timing vs actual parent source;transformed in-list bounds/midpoint;18dispatch/18slow-callback/16readiness losses preserve lift;1s readiness bound and late predicate refuse;5invalid limits;late final lift now honestly Deadline;foreign frame delegated without coordinate coercion. No actual Settings response.");}
'''
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--source',type=Path,required=True);p.add_argument('--parent-source',type=Path,required=True);p.add_argument('--touch-common',type=Path,required=True);p.add_argument('--out',type=Path,required=True);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=False);original=a.parent_source/'ZornUiScenePlan269.h';text=original.read_text().replace('namespace ZornUiScene269 {','namespace ZornUiOriginal269 {');assert text!=original.read_text();f=a.out/'scroll.cpp';f.write_text(text+'\n'+CODE);rows=[];env=os.environ|dict(ASAN_OPTIONS='symbolize=0',UBSAN_OPTIONS='symbolize=0:print_stacktrace=0',TSAN_OPTIONS='symbolize=0:halt_on_error=1')
    for san in ['address,undefined','thread']:
        exe=a.out/san.replace(',','-');args=['xcrun','clang++','-std=c++17','-O1','-g','-fno-omit-frame-pointer','-fsanitize='+san,'-I'+str(a.source),'-I'+str(a.touch_common),str(f),'-o',str(exe)];r=subprocess.run(args,capture_output=True,env=env,timeout=120);(a.out/(exe.name+'-compile.stderr')).write_bytes(r.stderr);assert not r.returncode,r.stderr.decode();r=subprocess.run([str(exe)],capture_output=True,env=env,timeout=120);(a.out/(exe.name+'-run.stderr')).write_bytes(r.stderr);assert not r.returncode,r.stderr.decode();print(r.stdout.decode().strip());rows.append(dict(sanitizer=san,arguments=args,stdout=r.stdout.decode()))
    pin=lambda p:dict(path=str(p.resolve()),sha256=hashlib.sha256(p.read_bytes()).hexdigest());(a.out/'result.json').write_text(json.dumps(dict(passed=True,sources=[pin(a.source/n) for n in ['ZornUiScenePlan269.h','ZornUiListScroll276.h']],actual_parent_source=pin(original),test_tool=pin(Path(__file__)),tests=rows,reference_adaptation='namespace only to compile actual parent269 body alongside current body',phone_access=False,Settings_scroll_qualified=False),indent=2)+'\n')
if __name__=='__main__':main()
