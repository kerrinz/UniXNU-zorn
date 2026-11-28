"""Compile actual video resource ownership with explicit synthetic host boundaries."""
import json
from pathlib import Path
from iris_supply_integration import dependency_paths, effective, overlays


def build_resources(repo, out, cxx_recipe, run, pin):
    folder=out/'resources';folder.mkdir()
    spec_path=repo/'native/ios26-video/RESOURCE-SOURCES.json'
    spec=json.loads(spec_path.read_text());inputs=[pin(spec_path)]
    for item in spec['inputs']:
        assert pin(Path(item['path']))['sha256']==item['sha256'],item['path']
        inputs.append(pin(Path(item['path'])))
    headers=folder/'host-headers'
    fixture=repo/'native/ios26-video/Test/resource-fixture.h'
    for name in ('IOKit/IOService.h','IOKit/IOMemoryDescriptor.h','IOKit/IOLocks.h',
                 'IOKit/IOPlatformExpert.h','IOKit/IOKitKeys.h','IOKit/IODeviceTreeSupport.h',
                 'IOKit/IOLib.h','libkern/c++/OSArray.h','libkern/c++/OSData.h','libkern/c++/OSSymbol.h',
                 'libkern/c++/OSSharedPtr.h','kern/sched_prim.h','machine/machine_routines.h'):
        path=headers/name;path.parent.mkdir(parents=True,exist_ok=True)
        path.write_text('#include "'+str(fixture)+'"\n')
    native_include=Path(spec['native_dt_entry']['path']).parent
    test=repo/'native/ios26-video/Test/video-resources.cpp';binary=folder/'check'
    commands=[run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-I',str(headers),'-I',str(native_include),'-I',str(out/'native-adt'),
        str(test),'-o',str(binary)],repo,folder/'host-build.log')]
    commands.append(run([str(binary)],repo,folder/'host-run.log'))
    source=repo/'native/ios26-video/IrisVideoResources26.cpp'
    data=json.loads(cxx_recipe.read_text());cmd=list(data['arguments']);target=folder/'IrisVideoResources26.o'
    cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
    for i,arg in enumerate(cmd[:-1]):
        if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
    cmd+=['-I',str(native_include),'-I',str(out/'native-adt')]
    native=run(cmd,Path(data['cwd']),folder/'native-build.log')
    native.update(recipe=pin(cxx_recipe),object=pin(target))
    used=[effective(p,overlays(cmd)) for p in dependency_paths(cmd)]
    native['project_inputs']=[pin(p) for p in dict.fromkeys(used) if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
    (folder/'IrisVideoResources26.o.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
    inputs += [pin(p) for p in (source,source.with_suffix('.h'),test,fixture,Path(__file__).resolve(),
        out/'native-adt/IrisVideoDtProperties26.inc',*[repo/'native/ios26-video'/name for name in
        ('IrisResourcesMethods26.inc','IrisResourcesStorage26.inc','IrisResourcesOwner26.inc')])]
    result=dict(passed=True,inputs=inputs,host=commands,native=native,
        startup_connected=False,phone_access=False,hardware_qualified=False)
    (folder/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return str(target),result
