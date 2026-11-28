"""Run real branch objects/board owner using extracted CCF declarations."""
import json
import re
from pathlib import Path
from iris_pll_objects_validation import declaration
from iris_supply_integration import overlays, effective, dependency_paths

def check_branch_objects(repo,folder,recipe,run,pin):
    out=folder/'branch-objects-host';out.mkdir()
    root=folder/'rcg-objects-host/ZornGen7NativeClockRoot.h'
    h=folder/'modified/ZornGen7GccGpuBranch.h';cpp=folder/'modified/ZornGen7GccGpuBranch.cpp'
    body=cpp.read_text();metadata=body[body.index('namespace {'):body.index('GccGpuBranch::GccGpuBranch(')]
    fixture=out/'ZornGen7NativeClockRoot.h'
    fixture.write_text(root.read_text()+'\nnamespace ZornGen7Clock {\n'+declaration(h.read_text(),'struct','SmmuClockBranchData')+'\n'+metadata+'\n}\n')
    fw_recipe, = folder.glob('*-ZornGen7NativeClockFirmware.cpo.command.json')
    args = json.loads(fw_recipe.read_text())['arguments']
    mapping = overlays(args)
    fw_header, = (effective(p, mapping) for p in dependency_paths(args)
                  if p.name == 'ZornGen7NativeClockFirmware.h')
    fw_source = effective(Path(args[args.index('-xc++') + 1]), mapping)
    fw = fw_header.read_text()
    namespace = declaration(fw, 'class', 'NativeClockFirmwareNamespace')
    observed = declaration(fw, 'struct', 'NativeClockObservedHardware')
    # The board fixture supplies IOKit allocation, interrupt state and locks.
    # Compile the entire selected namespace implementation for lookup tests.
    body = '\n'.join(line for line in fw_source.read_text().splitlines() if not line.startswith('#include'))
    (out / 'ProviderNamespace.inc').write_text(
        'namespace ZornGen7Clock {\n' + observed + '\n' + namespace + '\n}\n' + body)
    test=repo/'native/ios26-video/Test/branch-owner.cpp';binary=out/'check'
    commands=[run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-I',str(out),str(test),'-o',str(binary)],repo,out/'build.log')]
    commands.append(run([str(binary)],repo,out/'run.log'))
    # This producer validates each live getPathComponent() against its metadata.
    # The ADT name without the OF unit address is different from the CCF name.
    node_recipe,=folder.glob('*-ZornGen7ClockNodes26.cpo.command.json')
    node_args=json.loads(node_recipe.read_text())['arguments']
    node_vfs=overlays(node_args)
    node_meta,=(effective(p,node_vfs) for p in dependency_paths(node_args)
               if p.name=='ZornGen7NativeClockInputMetadata26.inc')
    gcc_name,=re.findall(r'\{"(/gcc@[^"]+)",0,properties_',node_meta.read_text())
    (out/'ControllerClockNode.h').write_text('constexpr char gccRuntimePath[]='+json.dumps(gcc_name)+';\n')
    controller=repo/'native/ios26-video/Test/controller-clocks.cpp'
    clock_binary=out/'controller-clocks'
    commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-I',str(out),str(controller),'-o',str(clock_binary)],repo,out/'controller-build.log'))
    commands.append(run([str(clock_binary)],repo,out/'controller-run.log'))
    result=dict(passed=True,commands=commands,inputs=[pin(p) for p in (root,h,cpp,test,controller,node_recipe,node_meta,fixture,fw_header,fw_source,fw_recipe,out/'ProviderNamespace.inc')],
        scope='Actual source metadata and production branch constructors/board methods; actual firmware namespace publication/lookup; synthetic IOKit/allocator/CCF core registration',hardware_qualified=False)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n');return result
