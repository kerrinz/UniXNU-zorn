#!/usr/bin/env python3
"""Test the production supplied VDD owner with explicit ARC/allocator boundaries."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from iris_pll_objects_validation import declaration
from iris_clock_sources import replace_once as one


def pin(p):return dict(path=str(p.resolve()),sha256=hashlib.sha256(p.read_bytes()).hexdigest())


def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--build',type=Path,required=True);ap.add_argument('--out',type=Path,required=True)
    args=ap.parse_args();repo=Path(__file__).resolve().parents[1];build=args.build.resolve();out=args.out.resolve();out.mkdir(parents=True,exist_ok=False)
    modified=build/'clocks/modified'
    enable=modified/'ZornGen7OwnedArcEnable.h';voltage=modified/'ZornGen7OwnedArcVoltage.h'
    # Keep actual private declarations/slots and friend boundaries. Primitive
    # ARC methods are fault-injection fixtures; production orchestration is
    # compiled unchanged and actual native ABI is checked by the full build.
    lines=['#pragma once','#include "mmcx-fixture.h"','namespace ZornGen7Rpmh {']
    for kind,name in [('enum class','OwnedSupplyEnableAssessment'),('struct','OwnedSupplyEnableResult'),('struct','OwnedSupplyDisableResult'),('class','NativeOwnedArcEnable')]:
        lines.append(declaration(enable.read_text(),kind,name))
    for kind,name in [('enum class','OwnedSupplyVoltageAssessment'),('struct','OwnedSupplyVoltageResult'),('class','NativeOwnedArcVoltage')]:
        lines.append(declaration(voltage.read_text(),kind,name))
    lines.append('}');header=out/'ZornGen7OwnedArcVoltage.h';header.write_text('\n'.join(lines)+'\n')
    (out/'IOKit').mkdir();(out/'IOKit/IOLib.h').write_text('#include "mmcx-fixture.h"\n')
    test=repo/'native/clock/Test/mmcx-supply.cpp';fixture=repo/'native/clock/Test/mmcx-fixture.h';binary=out/'check'
    commands=[]
    def run(cmd,name):
        p=subprocess.run(cmd,cwd=repo,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        log=out/name;log.write_bytes(p.stdout);commands.append(dict(arguments=cmd,exit=p.returncode,log=pin(log)))
        if p.returncode:raise RuntimeError(str(log))
    # Compile the real out-of-line calls with the same declarations as the board.
    rail = (modified / 'ZornGen7ClockVddPrepare.h').read_text()
    supplied = rail[rail.index('    NativeOwnedVddSupply *supplied_'):rail.index('    void *unpublished_allocation_')]
    (out / 'ZornGen7ClockVddPrepare.h').write_text('#pragma once\nnamespace ZornGen7Rpmh {\n'
        'class NativeVddRail { friend class ::ZornGen7DarwinBoardOwner;\n' + supplied + '};\n}\n')
    run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',
        '-I',str(out),'-I',str(fixture.parent),str(test),'-o',str(binary)],'build.log')
    run([str(binary)],'run.log')
    inputs=[enable,voltage,header,fixture,test,repo/'native/clock/NativeOwnedVddSupply.h',repo/'native/clock/NativeOwnedVddSupply.cpp',Path(__file__).resolve()]
    board_test=repo/'native/ios26-video/Test/supply-owner.cpp'
    body=board_test.read_text()
    # Reuse the established supply-owner IOKit/ARC boundary fixture. The new
    # lower companion records identities only; its real methods were tested
    # above, while this check compiles the actual board integration methods.
    body=one(body,'    bool exclusive_=false;','    bool exclusive_=false,has_supply_=false;')
    body=one(body,'struct NativeVddRail {','''static bool mmcxPrepare=true;
struct NativeOwnedVddSupply {
    NativeOwnedArcCore *core_;NativeCoreConsumer *consumer_;
    bool retained_=false;void *voltages_=nullptr,*enables_=nullptr,*disables_=nullptr;
    NativeOwnedVddSupply(NativeOwnedArcCore &c,NativeCoreConsumer &u,int &,int &,Lock *gate):core_(&c),consumer_(&u){assert(gate==startup && gate->held);}
    bool prepareActualHeldStartup(){assert(startup->held);return mmcxPrepare;}
};
struct NativeVddRail {
    NativeOwnedVddSupply *supplied_=nullptr;''')
    storage=repo/'native/ios26-video/IrisMmcxRailStorage26.inc'
    body=one(body,'#include "../IrisPllRailStorage26.inc"',
        '#include "../IrisPllRailStorage26.inc"\n'+declaration(storage.read_text(),'struct','IrisMmcxRailStorage26'))
    body=one(body,'        IrisPllRailStorage26 iris_pll_rail;',
        '        IrisPllRailStorage26 iris_pll_rail;\n        IrisMmcxRailStorage26 iris_mmcx_rail;')
    body=one(body,'#include "../IrisPllRailMethods26.inc"',
        '#include "../IrisPllRailMethods26.inc"\n#include "../IrisMmcxRailMethods26.inc"')
    body=one(body,'#include "../IrisPllRailOwner26.inc"',
        '#include "../IrisPllRailOwner26.inc"\n#include "../IrisMmcxRailOwner26.inc"')
    cases=repo/'native/ios26-video/Test/mmcx-owner-cases.inc'
    marker='    puts("PASS Iris owner wiring:'
    at=body.index(marker);body=body[:at]+cases.read_text()+body[at:]
    import re
    body=re.sub(r'#include "(\.\./[^"]+)"',lambda m:'#include "'+str((board_test.parent/m.group(1)).resolve())+'"',body)
    board=out/'board-owner.cpp';board.write_text(body);board_binary=out/'board-check'
    run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',
        '-DTEST_IRIS_PLL_RAIL=1',str(board),'-o',str(board_binary)],'board-build.log')
    run([str(board_binary)],'board-run.log')
    inputs += [board_test,storage,cases,board,repo/'native/ios26-video/IrisMmcxRailMethods26.inc',repo/'native/ios26-video/IrisMmcxRailOwner26.inc']
    result=dict(passed=True,commands=commands,inputs=[pin(p) for p in inputs],native_object=pin(build/'clocks/NativeOwnedVddSupply.o'),
        scope='Production NativeOwnedVddSupply with actual selected private ARC declarations; explicit synthetic ARC operation/lock/allocator boundaries. Not physical regulator or complete native CCF validation.',hardware_qualified=False)
    archive=out/'source-inputs';archive.mkdir()
    for i,p in enumerate(inputs):
        q=archive/(f'{i:02d}-'+p.name);q.write_bytes(p.read_bytes());result['inputs'][i]['archive']=pin(q)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS supplied VDD production lifetime/fault tests; synthetic lower ARC boundary')


if __name__=='__main__':main()
