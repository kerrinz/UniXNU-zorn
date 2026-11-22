"""Exercise the linked presenter entry, its refusal paths and retry attribution."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys

parent, source, out = map(Path, sys.argv[1:])
out.mkdir(parents=True)
fixture = Path(__file__).resolve().parent.parent / 'ios26-presenter-issuer425/check.cpp'
native = (source / 'ZornGen7HostRing26.cpp').read_text()
def section(start, end):
    a = native.index(start)
    return native[a:native.index(end, a)]
(out / 'issuer.inc').write_text(section('    bool cpuBlocksPresentation()', '    bool issuerHeld()'))
(out / 'presenter.inc').write_text(section('IOReturn ZornGen7HostRing26::bindPresentationOwner()', 'uint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299('))
helpers = section('enum class PresentWait550', 'IOLock *presentationLock()')
clock = """static uint64_t hostTicks=0;
static void clock_get_uptime(uint64_t *out){*out=hostTicks;}
static void absolutetime_to_nanoseconds(uint64_t ticks,uint64_t *out){*out=ticks*1000;}
"""
stub = fixture.read_text().replace('static ZornPresentWake384::Event presentationWake384;', clock+helpers+'\nstatic ZornPresentWake384::Event presentationWake384;')
stub = stub.replace('#include "issuer.inc"', 'bool presentationWaitingForApp472=false;\n#include "issuer.inc"')
stub = stub.replace('int main() {',section('extern "C" void zorn26_present_retry_us552','extern "C" void zorn26_present_wait_counts550')+'\nint main() {')
before = '    assert(owner.beginPresentation(10)==-1);'
assert stub.count(before)==1
stub = stub.replace(before, """
    uint32_t times[5]{};
    issuer.runtimeSubmit.pending=true;
    hostTicks=90;
    assert(owner.beginPresentation(9)==0);
    hostTicks=100;
    issuer.appExecutionPending=true;
    assert(owner.beginPresentation(9)==0);
    hostTicks=123;
    issuer.appExecutionPending=issuer.runtimeSubmit.pending=false;
    assert(owner.beginPresentation(9)==2);
    owner.endPresentation();
    zorn26_present_retry_us552(times);
    assert(times[3]==10 && times[2]==23);
    issuer.runtimeSubmit.pending=true;
    assert(owner.beginPresentation(9)==0);
    hostTicks=160;
    issuer.runtimeSubmit.pending=false;
    assert(owner.beginPresentation(8)==2);
    owner.endPresentation();
    issuer.runtimeVm.pending=true;
    assert(std::async(std::launch::async,[&]{return owner.beginPresentation(9);}).get()==0);
    issuer.runtimeVm.pending=false;
    hostTicks=210;
    assert(owner.beginPresentation(9)==2);
    owner.endPresentation();
    zorn26_present_retry_us552(times);
    assert(times[3]==10 && times[2]==23);
"""+before)
marker = '    uint32_t times[5]{};'
stub = stub.replace(marker, """
    PendingFence553 sample;
    sample.arm(8,7,8);
    auto stale = sample.beforeRead();
    sample.finish(false,99);
    sample.arm(8,7,8);
    sample.afterRead(stale,7,6);
    sample.finish(true,11);
    sample.arm(9,7,9);
    auto active = sample.beforeRead();
    sample.afterRead(active,8,7);
    sample.afterRead(active,9,9);
    sample.finish(true,17);
    sample.arm(9,7,9);
    sample.finish(true,13);
    sample.arm(10,10,10);
    sample.finish(true,5);
    PendingFence553 probe;
    probe.arm(10,3,6);
    auto first = probe.beforeRead();
    probe.afterRead(first,6,4);
    probe.afterRead(probe.beforeRead(),6,7);
    probe.afterRead(first,6,5);
    probe.finish(true,19);
    probe.arm(10,3,6);
    probe.afterRead(first,6,8);
    probe.afterRead(probe.beforeRead(),6,0);
    probe.finish(true,11);
    probe.arm(10,3,10);
    probe.afterRead(probe.beforeRead(),10,9);
    probe.finish(true,5);
    probe.arm(10,10,8);
    probe.finish(true,7);
    assert(probe.producerTicks[0]==5 && probe.producerTicks[1]==11 &&
           probe.producerTicks[2]==19 && probe.producerTicks[3]==7);
    assert(sample.counts[0]==2 && sample.elapsed[0]==18);
    assert(sample.counts[1]==1 && sample.elapsed[1]==17);
    assert(sample.counts[2]==1 && sample.elapsed[2]==11);
"""+marker)
cpp=out/'check.cpp'
cpp.write_text(stub)
commands=[]
for flags in ['address,undefined','thread']:
    binary=out/flags
    cmd=['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
         '-fsanitize='+flags,'-fno-sanitize-recover=all','-I'+str(source),str(cpp),'-o',str(binary)]
    subprocess.run(cmd,check=True)
    commands.append(dict(build=cmd,stdout=subprocess.check_output([binary],text=True,timeout=20)))
(out/'result.json').write_text(json.dumps(dict(passed=True,checks=commands,
    source_sha256=hashlib.sha256(native.encode()).hexdigest()),indent=2)+'\n')
