"""Compile PLL object fields against extracted actual native declarations."""
import json
import re
from pathlib import Path
from iris_supply_integration import overlays,effective,dependency_paths


def declaration(text,kind,name):
    match=re.search(r'\b'+kind+r'\s+'+name+r'\b[^;{]*\{',text)
    assert match,name
    at=match.end();depth=1
    while depth:
        depth+=(text[at]=='{')-(text[at]=='}');at+=1
    assert text[at]==';',name
    return text[match.start():at+1]


def check_objects(repo,folder,board_recipe,run,pin):
    data=json.loads(board_recipe.read_text());cmd=data['arguments'];mapping=overlays(cmd)
    headers={}
    for p in dependency_paths(cmd):
        if p.suffix=='.h':
            actual=effective(p,mapping)
            if actual.is_file():headers.setdefault(p.name,actual)
    out=folder/'objects-host';out.mkdir();used=[]
    def get(file,kind,name):
        p=headers[file];used.append(pin(p));return declaration(p.read_text(),kind,name)
    lines=['#pragma once','#include <cstdint>','#include <cstddef>',
        'struct IORecursiveLock { bool held=false; }; struct OSObject; class ZornGen7DarwinBoardOwner;',
        'namespace ZornGen7RegisterConfig {',get('ZornGen7RegisterConfig.h','struct','Region'),'}',
        'namespace ZornGen7Rpmh {',
        '// Test identity only; no voltage operation is implemented or called.',
        'struct NativeVddClassVote {};',
        get('ZornGen7ClockVddPrepare.h','struct','ActualClockVddFields'),
        get('ZornGen7ClockVddRateChange.h','struct','ActualClockVddRateFields'),'}',
        'namespace ZornGen7Clock {',
        'class NativeClockHardware; class NativeClockRoot; class NativeClockRegistry; class HubReadOnlyDivider;',
        'class NativeClockRateNode; struct NativeClockPrimaryConsumer; struct ActualRpmhXoBinding;',
        'struct ActualRcgAtomicBinding; struct ActualBranchAtomicBinding; struct ActualGccAtomicBinding;',
        'struct ActualRcgFields; struct NativePll1Configuration; struct ActualPll1ParentRateFields;',
        get('ZornGen7NativeClockRound.h','enum class','NativeRateOps'),
        get('ZornGen7NativeCcfPrepare.h','enum class','NativePrepareOps'),
        get('ZornGen7GmuPll1Enable.h','enum class','PllEnableSource'),
        get('ZornGen7GmuPll1Enable.h','struct','ActualPll1VoteFields'),
        get('ZornGen7GmuPll1Prepare.h','struct','ActualPll1PrepareFields'),
        get('ZornGen7NativeCcfPrepare.h','struct','ActualPllAtomicBinding'),
        get('ZornGen7NativeCcfPrepare.h','struct','ActualPllPrepareBinding'),
        get('ZornGen7Rcg2Source.h','enum class','RcgSource'),
        get('ZornGen7GmuRcg2Enable.h','struct','ActualRcgEnableFields'),
        get('ZornGen7NativeCcfPrepare.h','struct','ActualRcgAtomicBinding'),
        get('ZornGen7GmuRcg2.h','struct','ActualRcgFields'),
        get('ZornGen7GccGpuBranch.h','enum class','GccGpuBranchSource'),
        get('ZornGen7NativeCcfPrepare.h','struct','ActualGccAtomicBinding'),
        get('ZornGen7NativeCcfPrepare.h','struct','ActualNativeAtomicBindings'),
        get('ZornGen7NativeClockRound.h','struct','NativePllVcoRange'),
        get('ZornGen7GmuPll1Rate.h','struct','ActualPll1RateFields'),
        get('ZornGen7NativeClockRegistry.h','struct','NativeClockRegistrationName'),
        get('ZornGen7NativeClockFirmware.h','enum class','ClockPropertyState'),
        'struct NativeClockFirmwareNode;',
        get('ZornGen7NativeClockFirmware.h','struct','NativeClockFirmwareSpecifier'),
        get('ZornGen7NativeClockFirmware.h','struct','NativeClockFirmwareNode'),
        get('ZornGen7NativeClockFirmware.h','struct','NativeClockFirmwareConsumer')]
    for name in ('NativeClockSourceOps','NativeClockSourceParent','ActualNativeClockProviderFields','ActualNativeClockInitData'):
        lines.append(get('ZornGen7NativeClockRoot.h','struct',name))
    lines += [get('ZornGen7NativeClockRoot.h','class','NativeClockHardware'),'}']
    fixture=out/'ZornGen7NativeClockRoot.h';fixture.write_text('\n'.join(lines)+'\n')
    test=repo/'native/ios26-video/Test/pll-objects.cpp';binary=out/'check'
    commands=[run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-I',str(out),str(test),'-o',str(binary)],repo,out/'build.log')]
    commands.append(run([str(binary)],repo,out/'run.log'))
    # Compile the real board method and controller constructor. Synthetic IOKit
    # services supply only property/identity/allocation boundaries; any call to
    # CCF sync aborts, since this entry is strictly CPU preparation.
    board=effective(Path(cmd[cmd.index('-xc++')+1]),mapping)
    controller=declaration(board.read_text(),'struct','OwnedNativeClockController')
    supply=repo/'native/ios26-video/IrisSupplyOwner26.inc'
    body=supply.read_text();start=body.index('bool irisSupplyDevice26(')
    helper=body[start:body.index('\n}\n}',start)+2]
    owner_fixture=out/'IrisPllOwnerActual.inc'
    owner_fixture.write_text(controller+'\n'+helper+'\n')
    owner_test=repo/'native/ios26-video/Test/pll-owner.cpp';owner_binary=out/'owner-check'
    commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-I',str(out),str(owner_test),'-o',str(owner_binary)],repo,out/'owner-build.log'))
    commands.append(run([str(owner_binary)],repo,out/'owner-run.log'))
    # Compare every sparse FMAX entry and VCO range to the pinned K80 source.
    source=repo.parent/'zorn-kernel/drivers/clk/qcom/videocc-pineapple.c'
    public=json.loads((repo/'native/ios26-video/PLL-RAIL-SOURCES.json').read_text())['public_sources']
    for item in public:
        assert pin(Path(item['path']))['sha256']==item['sha256']
    text=source.read_text();model=(repo/'native/ios26-video/IrisPllClock26.cpp').read_text()
    maxima=list(map(int,re.search(r'videoRateMax26\[\]=\{([^}]+)',model).group(1).split(',')))
    levels=(repo.parent/'zorn-kernel/drivers/clk/qcom/vdd-level.h').read_text()
    enum=declaration(levels,'enum','vdd_levels')
    symbols=re.findall(r'\bVDD_[A-Z0-9_]+\b',re.sub(r'/\*.*?\*/','',enum,flags=re.S))
    for pll in ('video_cc_pll0','video_cc_pll1'):
        block=declaration(text,'struct clk_alpha_pll',pll)
        entries=re.findall(r'\[(VDD_[A-Z0-9_]+)\]\s*=\s*(\d+)',block)
        expected=[0]*symbols.index('VDD_NUM')
        for key,value in entries:expected[symbols.index(key)]=int(value)
        assert expected==maxima,(pll,expected,maxima)
    source_vco=re.search(r'lucid_ole_vco\[\].*?\{\s*\{\s*(\d+),\s*(\d+),\s*0\s*\}',text,re.S)
    native_vco=re.search(r'videoVco26\[\]=\{\{(\d+),(\d+)\}\}',model)
    assert source_vco.groups()==native_vco.groups()
    result=dict(passed=True,commands=commands,declarations=list({x['path']:x for x in used}.values()),
        fixture=pin(fixture),test=pin(test),owner_test=pin(owner_test),owner_fixture=pin(owner_fixture),
        owner_inputs=[pin(board),pin(supply),pin(repo/'native/ios26-video/Test/resource-fixture.h')],
        source=pin(source),source_table=pin(repo.parent/'zorn-kernel/drivers/clk/qcom/vdd-level.h'),
        fmax=maxima,vco=[int(x) for x in native_vco.groups()],hardware_qualified=False)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
