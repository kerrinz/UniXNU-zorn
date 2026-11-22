"""Run the existing native issuer fixture with overlapping CPU and GPU blockers."""
from pathlib import Path
import hashlib
import json
import sys
import subprocess

parent,source,out=(Path(arg).resolve() for arg in sys.argv[1:])
out.mkdir(parents=True,exist_ok=True)
fixture=Path(__file__).resolve().parent.parent/'ios26-presenter-issuer425/check.cpp'
stub=fixture.read_text()
native=(source/'ZornGen7HostRing26.cpp').read_text()
old=(parent/'source/ZornGen7HostRing26.cpp').read_text()
def cut(text,a,b):
    begin=text.index(a)
    return text[begin:text.index(b,begin)]
enum=cut(native,'enum class PresentWait550','IOLock *presentationLock()')
stub=stub.replace('static ZornPresentWake384::Event presentationWake384;',enum+'\nstatic ZornPresentWake384::Event presentationWake384;')
stub=stub.replace('#include "issuer.inc"','bool presentationWaitingForApp472=false;\n#include "issuer.inc"')
(out/'issuer.inc').write_text(cut(native,'    bool cpuBlocksPresentation()', '    bool issuerHeld()'))
(out/'presenter.inc').write_text(cut(native,'IOReturn ZornGen7HostRing26::bindPresentationOwner()', 'uint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299('))
assert cut(native,'    const uint32_t tail=s.native.lastSubmitted();','void ZornGen7HostRing26::endPresentation()').replace('''if(completed<tail) {
        notePresentWait550(PresentWait550::Fence);
        return refuse(0);
    }''','if(completed<tail)return refuse(0);')==cut(old,'    const uint32_t tail=s.native.lastSubmitted();','void ZornGen7HostRing26::endPresentation()')
marker='    assert(owner.beginPresentation(10)==-1);'
assert stub.count(marker)==1
stub=stub.replace(marker,'''
    for (bool *flag : {&issuer.appExecutionPending,&issuer.appOobTransition,
                       &issuer.appOperationPending,&issuer.kernelIoClosing,&issuer.kernelProcessClosing}) {
        issuer.lockIssuer(); *flag=true; issuer.unlockIssuer();
        auto epoch=presentationWake384.snapshot();
        assert(owner.beginPresentation(9)==0 && issuer.presentationWaitingForApp472);
        issuer.lockIssuer(); issuer.runtimeVm.pending=true; issuer.unlockIssuer();
        assert(presentationWake384.snapshot()==epoch);
        issuer.lockIssuer(); *flag=false; issuer.unlockIssuer();
        assert(presentationWake384.snapshot()==epoch+1 && owner.beginPresentation(9)==0);
        issuer.lockIssuer(); issuer.runtimeVm.pending=false; issuer.unlockIssuer();
        assert(owner.beginPresentation(9)==2); owner.endPresentation();
    }
    issuer.lockIssuer(); issuer.appExecutionPending=true;issuer.appOobTransition=true;issuer.unlockIssuer();
    auto both=presentationWake384.snapshot();
    assert(owner.beginPresentation(9)==0);
    issuer.lockIssuer(); issuer.appExecutionPending=false;issuer.unlockIssuer();
    assert(presentationWake384.snapshot()==both);
    issuer.lockIssuer();issuer.appOobTransition=false;issuer.unlockIssuer();
    assert(presentationWake384.snapshot()==both+1);
    assert(presentWaitCounts550[unsigned(PresentWait550::CpuWake)]==6);
'''+marker)
cpp=out/'check.cpp';cpp.write_text(stub)
results={}
for name,san in [('address','address,undefined'),('thread','thread')]:
    binary=out/name
    args=['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize='+san,
          '-fno-sanitize-recover=all','-I'+str(source),str(cpp),'-o',str(binary)]
    subprocess.run(args,check=True);results[name]=dict(command=args,stdout=subprocess.check_output([binary],text=True,timeout=20).strip())
(out/'result.json').write_text(json.dumps(dict(passed=True,checks=results,source_sha256=hashlib.sha256(native.encode()).hexdigest(),
    base_fixture_sha256=hashlib.sha256(fixture.read_bytes()).hexdigest(),locked_fence_and_lifecycle_checks_identical=True),indent=2)+'\n')
