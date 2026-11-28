"""Compile the actual divider objects/owner against extracted native types."""
import json
from pathlib import Path
from iris_supply_integration import overlays,effective,dependency_paths
from iris_pll_objects_validation import declaration


def check_divider_objects(repo,folder,recipe,run,pin):
    out=folder/'divider-objects-host';out.mkdir()
    cmd=json.loads(recipe.read_text())['arguments'];mapping=overlays(cmd);headers={}
    for p in dependency_paths(cmd):
        if p.suffix=='.h' and effective(p,mapping).is_file():headers.setdefault(p.name,effective(p,mapping))
    root=folder/'rcg-objects-host/ZornGen7NativeClockRoot.h'
    (out/root.name).write_bytes(root.read_bytes())
    meta=repo/'native/clock/ZornNativeReadOnlyDividerSource.h';(out/meta.name).write_bytes(meta.read_bytes())
    header=headers['ZornGen7HubReadOnlyDivider.h'];body=header.read_text()
    native=folder/'modified/ZornGen7HubReadOnlyDivider.cpp';cpp=native.read_text()
    ctor=cpp[cpp.index('HubReadOnlyDivider::HubReadOnlyDivider('):cpp.index('\nDividerReadResult HubReadOnlyDivider::')]
    round_header=headers['ZornGen7NativeClockRound.h'];round_text=round_header.read_text()
    helpers=round_text[round_text.index('constexpr ReadOnlyDividerSource nativeDividerSource'):round_text.index('constexpr bool nativeVideoRcg')]
    fixture=out/header.name
    fixture.write_text('#pragma once\n#include "ZornNativeReadOnlyDividerSource.h"\nnamespace ZornGen7Clock {\n'+
        '\n'.join(declaration(body,k,n) for k,n in [('enum class','DividerReadAssessment'),('struct','DividerReadResult'),('class','HubReadOnlyDivider')])+
        '\n'+ctor+'\n'+helpers+'\n}\n')
    test=repo/'native/ios26-video/Test/divider-owner.cpp';binary=out/'check'
    commands=[run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',
        '-I',str(out),str(test),'-o',str(binary)],repo,out/'build.log')]
    commands.append(run([str(binary)],repo,out/'run.log'))
    result=dict(passed=True,commands=commands,test=pin(test),fixture=pin(fixture),root_fixture=pin(root),
        inputs=[pin(p) for p in (header,native,round_header,meta,repo/'native/ios26-video/Test/resource-fixture.h')],
        scope='Actual native divider constructor,video objects and owner bodies; synthetic IOKit/allocator/CCF registration boundaries',
        hardware_qualified=False)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
