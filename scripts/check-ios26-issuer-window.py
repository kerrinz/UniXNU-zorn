#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the actual generated issuer release block with simulated XNU events.

Pass two generated kernel/source directories from the same configuration,
with --zorn-swipe-issuer-window enabled only for --source.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

args = argparse.ArgumentParser(description=__doc__)
args.add_argument('--source', required=True, type=Path)
args.add_argument('--baseline', required=True, type=Path)
options = args.parse_args()
host = 'ZornGen7HostRing26.cpp'
s = (options.source / host).read_text()
baseline = (options.baseline / host).read_text()
start = s.index('    const auto windowEpoch = ')
end = s.index('    bool nativePending=false;raw=quiesceKernelIo(waitBudgetUs,&nativePending);', start)
original = (s[:start].rstrip() + '\n' + s[end:]).replace('    zornHandover26.captured(epoch);\n', '')


def comparable(source):
    # Kernel staging substitutes the absolute path to ZornRingDvfs26.inc.
    return [line for line in source.splitlines()
            if not (line.startswith('#include "/') and line.endswith('/ZornRingDvfs26.inc"'))]


if comparable(original) != comparable(baseline):
    raise SystemExit('Host ring differs outside the tested release and capture sites')

code = r'''
#include "ZornHandover26.h"
#include <cassert>
#include <cstdio>
enum class ZornGen7AppOperation26 {Submit, Map};
enum {NativeAdrenoRingFenceTimeout,NativeAdrenoRingFenceComplete,Fault};
constexpr int NSEC_PER_USEC=1000,THREAD_UNINT=1,TIMEOUT_URGENCY_SYS_CRITICAL=2,TIMEOUT_NO_LEEWAY=0,THREAD_WAITING=3,THREAD_CONTINUE_NULL=0,THREAD_TIMED_OUT=4,kIOReturnNotReady=9;
using event_t=void*;
struct Host {
  ZornHandover26 zornHandover26{};
  uint32_t zorn_bench_epoch=1, irqCandidates=4,stopped=0;
  uint64_t us=100;
  bool appOperationPending=true, physicalContextAuthorized=true, locked=true, waitLocked=false;
  ZornGen7AppOperation26 appOperationKind=ZornGen7AppOperation26::Submit;
  int appOperationThread=1,gate=0,waitGate=0,scenario=0,renewed=0,slept=0;
  Host *clientState_=this;
  struct Submit { bool outstanding(){return true;} } submit;
  struct Ring {
    unsigned tail=30; int probe=0, status=NativeAdrenoRingFenceTimeout;
    unsigned lastSubmitted(){return tail;}
    unsigned completedFence(){return tail-1;}
    int observeFence(unsigned f,void*,int n,void*){assert(f==tail && !n);++probe;return status;}
  } native;
  bool appSerialHeld(){return true;}
  bool issuerHeld(){return locked;}
  bool physicalContextHeld(){return physicalContextAuthorized && locked;}
  bool physicalContextIdentity(){return locked && scenario!=5;}
  int guard(Host *){return stopped || (renewed && scenario==8);}
  bool IORecursiveLockHaveLock(int *){return false;}
  void IOLockLock(int){assert(!waitLocked);waitLocked=true;}
  void IOLockUnlock(int){assert(waitLocked);waitLocked=false;}
  void unlockIssuer(){
    assert(locked && !physicalContextAuthorized && !waitLocked);
    locked=false;
    if(scenario==2) ++irqCandidates;
    if(scenario==3) ++zorn_bench_epoch;
    if(scenario==4) stopped=1;
    if(scenario==7) ++native.tail;
    if(scenario==9) us+=4000000;
  }
  void lockIssuer(){assert(!locked && !waitLocked);locked=true;}
  void clock_interval_to_deadline(unsigned v,int,uint64_t *p){assert(v<=8000);*p=us+v;}
  int assert_wait_deadline_with_leeway(void*,int,int,uint64_t,int){assert(!locked&&waitLocked);return scenario==10?0:THREAD_WAITING;}
  int thread_block(int){
    assert(!locked && !waitLocked && !physicalContextAuthorized);
    ++slept;us+=8000;
    zornHandover26.captured(zorn_bench_epoch);
    return scenario==1?THREAD_TIMED_OUT:0;
  }
  uint64_t nativeNow(void*){return us;}
  int current_thread(){return 1;}
  int finish(int e){assert(locked && !waitLocked && e);return e;}
  int run(uint32_t &waitBudgetUs){
    Host &s=*this;
    Host *target=this;
    int raw=0;
    auto refresh=[&]{assert(locked && !physicalContextAuthorized);++renewed;us+=1;physicalContextAuthorized=scenario!=6;return scenario==6?7:0;};
'''
code += s[start:end] + r'''
    assert(physicalContextHeld());
    return 0;
  }
};
int main(){
 for(int i=0;i<=14;++i){
   Host h{};h.scenario=i;
   if(i==11)h.native.status=NativeAdrenoRingFenceComplete;
   if(i==12)h.native.status=Fault;
   if(i==13)h.appOperationKind=ZornGen7AppOperation26::Map;
   if(i==14)h.zorn_bench_epoch=2;
   uint32_t budget=3000000;
   const int result=h.run(budget);
   assert(h.locked && !h.waitLocked && !h.zornHandover26.windowEpoch);
   assert(bool(result)==((i>=4 && i<=9) || i==12));
   assert(h.slept==(i<=1 || (i>=5 && i<=8)));
   assert(h.renewed==(i<=10 && i!=5));
   if(!result)assert(budget==3000000-8000u*h.slept-h.renewed);
 }
 std::puts("PASS generated restore, IRQ races, stale context, altered tail, timer, budget and unchanged original drain");
}
'''

with tempfile.TemporaryDirectory(prefix='zorn-issuer-') as tmp:
    fixture = Path(tmp) / 'window.cpp'
    exe = Path(tmp) / 'window'
    fixture.write_text(code)
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(options.source), str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
