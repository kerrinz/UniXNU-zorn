"""Source fixup comparison and production VIDEOCC board sequence fault checks."""
import hashlib
import json
from pathlib import Path
import re
from iris_pll_objects_validation import declaration


def check_vidc_binding(repo, out, pin):
    from iris_native_adt import load_sources
    spec, dt, _ = load_sources()
    root = dt.read_fdt(Path(spec['recovery_fdt']['path']).read_bytes())
    soc, = (node for node in root.children if node.name == 'soc')
    nodes = {node.name: node for node in soc.children}
    gcc, video, vidc = (nodes[key] for key in ('clock-controller@100000', 'clock-controller@aaf0000', 'qcom,vidc@aa00000'))
    inputs = json.loads((repo/'native/ios26-video/INTERFACE-SOURCES.json').read_text())['public_files']
    sources = {}
    for item in inputs:
        path = Path(item['path'])
        assert pin(path)['sha256'] == item['sha256']
        sources[path.name] = path.read_text()
    def binding(prefix, name):
        header = sources[f'qcom,{prefix}-pineapple.h']
        return int(re.search(r'^#define\s+' + name + r'\s+(\d+)$', header, re.M)[1])
    assert gcc.scalar('#clock-cells') == 1
    gh, vh = gcc.scalar('phandle'), video.scalar('phandle')
    assert video.strings('clock-names')[-1] == 'iface'
    assert video.cells('clocks')[-2:] == [gh, binding('gcc','GCC_VIDEO_AHB_CLK')]
    clock_names=vidc.strings('clock-names')
    symbols=['GCC_VIDEO_AXI0_CLK','VIDEO_CC_MVS0C_CLK','VIDEO_CC_MVS0_CLK','VIDEO_CC_MVS0_CLK_SRC']
    assert clock_names==[symbol.lower() for symbol in symbols]
    indices=[binding('gcc' if i==0 else 'videocc',symbol) for i,symbol in enumerate(symbols)]
    assert vidc.cells('clocks')==[cell for i,index in enumerate(indices) for cell in ((gh if i==0 else vh),index)]
    assert indices==[188,6,2,3]
    ctl, hw = nodes['qcom,gdsc@aaf804c'], nodes['qcom,gdsc@aaf80a4']
    assert vidc.scalar('iris-ctl-supply') == hw.scalar('parent-supply') == ctl.scalar('phandle')
    assert vidc.scalar('vcodec-supply') == hw.scalar('phandle')
    assert hw.strings('regulator-name') == ['video_cc_mvs0_gdsc']
    power=json.loads((repo/'native/ios26-video/IRIS33-POWER-SOURCES.json').read_text())
    table,= [row for row in power['files'] if row['path'].endswith('/msm_vidc_pineapple.c')]
    path=repo.parent/table['path']
    assert pin(path)['sha256']==table['sha256']
    matches=re.findall(r'\{\s*"([^"]+)",\s*(\w+),\s*(\d+)\s*\}',
        path.read_text().split('pineapple_clk_table[] = {',1)[1].split('};',1)[0])
    assert matches==list(zip(clock_names,symbols,['0','0','0','1']))
    assert gcc.scalar('#reset-cells') == video.scalar('#reset-cells') == 1
    names = vidc.strings('reset-names')
    assert names == ['video_axi_reset','video_xo_reset','video_mvs0c_reset','video_mvs0_reset']
    cells = vidc.cells('resets')
    assert len(cells) == 2*len(names)
    refs = []
    for i, symbol in enumerate(('GCC_VIDEO_AXI0_CLK_ARES','VIDEO_CC_XO_CLK_ARES','VIDEO_CC_MVS0C_CLK_ARES','VIDEO_CC_MVS0_CLK_ARES')):
        prefix, handle = ('gcc',gh) if i == 0 else ('videocc',vh)
        index = binding(prefix,symbol)
        assert cells[2*i:2*i+2] == [handle,index]
        source = sources[f'{prefix}-pineapple.c']
        entry = re.search(r'\['+symbol+r'\]\s*=\s*\{\s*(0x[0-9a-f]+),\s*(\d+)\s*\}',source)
        assert entry and int(entry[2]) == 2
        refs.append(dict(name=names[i], provider=prefix, index=index, offset=int(entry[1],16), bit=int(entry[2])))
    assert 'fsleep(rst->reset_map[id].udelay ?: 1)' in sources['reset.c']
    values = ', '.join(hex(ref['offset']) for ref in refs)
    (out/'VidcResetReference.h').write_text(f'#pragma once\nconstexpr uint32_t resetOffsets[] = {{{values}}};\n')
    return dict(recovery_fdt=spec['recovery_fdt'], vidc_clocks=list(zip(clock_names,indices)), resets=refs, iface=video.cells('clocks')[-1], axi0=vidc.cells('clocks')[1])


def check_iris33_power_source(repo, binding, out):
    manifest = json.loads((repo/'native/ios26-video/IRIS33-POWER-SOURCES.json').read_text())
    files = {}
    for item in manifest['files']:
        path = repo.parent/item['path']
        data = path.read_bytes()
        assert hashlib.sha256(data).hexdigest() == item['sha256']
        files[path.name] = data.decode()
    platform = files['msm_vidc_pineapple.c']
    assert 'of_device_is_compatible(dev->of_node, "qcom,sm8650-vidc-v2")' in platform
    assert 'core->res_ops = get_res_ops_ext();' in platform
    assert '.vpu_ver = VPU_VERSION_IRIS33,' in platform
    assert '.fwname = "vpu33_4v"' in platform
    table = platform.split('pineapple_clk_reset_table[] = {',1)[1].split('};',1)[0]
    assert re.findall(r'\{\s*"([^"]+)",\s*(\d)',table) == [
        (item['name'], '1' if item['name']=='video_xo_reset' else '0') for item in binding['resets']]
    body = files['msm_vidc_iris33.c'].split('static int __power_on_iris33_controller(',1)[1].split('return 0;',1)[0]
    ops = re.findall(r'call_res_op\(core, (\w+), core, "([^"]+)"\)|usleep_range\((\d+), (\d+)\)',body)
    flow = [[op, name] if op else ['delay_us', int(low), int(high)] for op,name,low,high in ops]
    assert flow == [['gdsc_on','iris-ctl'], ['reset_control_assert','video_axi_reset'],
                    ['reset_control_assert','video_mvs0c_reset'], ['delay_us',1000,1100],
                    ['reset_control_deassert','video_axi_reset'], ['reset_control_deassert','video_mvs0c_reset'],
                    ['clk_enable','gcc_video_axi0_clk'], ['clk_enable','video_cc_mvs0c_clk']]
    hardware = files['msm_vidc_iris33.c'].split('static int __power_on_iris33_hardware(',1)[1].split('static int ',1)[0]
    hw_ops = re.findall(r'call_res_op\(core, (\w+), core, "([^"]+)"\)',hardware)
    assert hw_ops == [('gdsc_on','vcodec'), ('clk_enable','video_cc_mvs0_clk'), ('gdsc_off','vcodec')]
    raw_table = platform.split('pineapple_freq_table_v2[] = {',1)[1].split('};',1)[0]
    rates = [int(rate) for rate in re.findall(r'\{(\d+)\}',raw_table)]
    assert '((struct freq_table *)b)->freq -' in files['resources.c']
    assert 'sort(clks->freq_tbl, clks->count, sizeof(*clks->freq_tbl), cmp, NULL)' in files['resources.c']
    ratio = int(re.search(r'^#define MSM_VIDC_CLOCK_SOURCE_SCALING_RATIO (\d+)$',files['msm_vidc_power.h'],re.M)[1])
    assert 'freq_tbl[0].freq' in files['msm_vidc_iris33.c']
    assert 'srate = rate * MSM_VIDC_CLOCK_SOURCE_SCALING_RATIO;' in files['resources_ext.c']
    assert 'clk_set_rate(cl->clk, srate)' in files['resources_ext.c']
    assert max(rates)==533333333 and ratio==3
    presets = platform.split('pineapple_reg_preset_table[] = {',1)[1].split('};',1)[0]
    variant = files['msm_vidc_iris33.c']
    common = files['msm_vidc_variant.c']
    assert 'new_val = (prev_val & ~mask) | (value & mask);' in common
    assert 'rc = __write_register_masked(core, reg_prst[cnt].reg,' in common
    section = variant.split('__set_registers(core);',1)[1].split('} else if',1)[0]
    direct = re.findall(r'__write_register\(core,\s*(\w+),\s*(0x\w+)\)',section)
    assert len(direct)==3 and len(re.findall(r'\{[^{}]+\}',presets))==12
    defines = [line for line in variant.splitlines() if line.startswith('#define NOC_BASE_OFFS ')]
    for name, _ in direct:
        defines += [line for line in variant.splitlines() if line.startswith('#define '+name+' ')]
    assert len(defines)==4
    direct_rows = ','.join('{'+name+','+value+'}' for name,value in direct)
    primary = files['venus_hfi.c'].split('irqreturn_t venus_hfi_isr(', 1)[1].split('}', 1)[0]
    assert primary.index('disable_irq_nosync(irq)') < primary.index('return IRQ_WAKE_THREAD')
    worker = files['venus_hfi.c'].split('irqreturn_t venus_hfi_isr_handler(', 1)[1].split('return IRQ_HANDLED', 1)[0]
    assert worker.index('clear_interrupt, core') < worker.index('__response_handler(core)') < worker.index('enable_irq(irq)')
    ack = variant.split('static int __clear_interrupt_iris33(', 1)[1].split('static int __boot_firmware_iris33', 1)[0]
    assert ack.index('__read_register(core, WRAPPER_INTR_STATUS_IRIS33') < ack.index('__write_register(core, CPU_CS_A2HSOFTINTCLR_IRIS33, 1)')
    for symbol in ('VCODEC_CPU_CS_IRIS33', 'WRAPPER_BASE_OFFS_IRIS33', 'WRAPPER_INTR_MASK_IRIS33',
                   'WRAPPER_INTR_STATUS_IRIS33', 'CPU_CS_A2HSOFTINTCLR_IRIS33',
                   'WRAPPER_INTR_MASK_A2HWD_BMSK_IRIS33', 'WRAPPER_INTR_MASK_A2HCPU_BMSK_IRIS33'):
        defines.append(re.search(r'^#define\s+' + symbol + r'\s+[^\n]+', variant, re.M)[0])
    (out/'VidcRegisterReference.h').write_text(
        '#pragma once\n' + '\n'.join(defines) + '\nconstexpr uint32_t expectedPresets[][3]={' + presets +
        '};\nconstexpr uint32_t expectedDirect[][2]={' + direct_rows + '};\n')
    for operation in ('enable','disable'):
        routine = files['resources_ext.c'].split('static int __'+operation+'_regulator(',1)[1].split('break;',1)[0]
        acquire = routine.index('reset_control_acquire, core, "video_xo_reset"')
        toggle = routine.index('regulator_'+operation+'(rinfo->regulator)')
        release = routine.index('reset_control_release, core, "video_xo_reset"')
        assert acquire < toggle < release
    return dict(commit=manifest['commit'], controller=flow, hardware=hw_ops, source_request_hz=max(rates)*ratio, xo_exclusive_during_gdsc=True)


def check_probe(repo,folder,run,pin):
    out=folder/'probe-host';out.mkdir();commands=[]
    binding=check_vidc_binding(repo,out,pin)
    power_source=check_iris33_power_source(repo,binding,out)
    header=folder/'modified/ZornGen7NativeClockRoot.h'
    text=header.read_text()
    (out/'ClockProbeActualResults.h').write_text('#pragma once\n#include <cstdint>\nnamespace ZornGen7Clock {\nenum class ClockRegistrationAssessment : uint32_t;\n'+
        declaration(text,'enum class','ClockCoreFactoryAssessment')+'\n'+declaration(text,'struct','ClockCoreFactoryResult')+'\n}\n')
    # The host fixture supplies kernel primitives and the production reset source uses their normal includes.
    for name in ('IOKit/IOTypes.h','IOKit/IOLocks.h','IOKit/IOLib.h','IOKit/IOMemoryDescriptor.h','kern/sched_prim.h',
                 'machine/machine_routines.h','libkern/OSAtomic.h','libkern/OSByteOrder.h','mach/task.h',
                 'mach/kern_return.h','mach/semaphore.h','kern/clock.h'):
        shim=out/name
        shim.parent.mkdir(exist_ok=True)
        shim.write_text('#pragma once\n')
    test=repo/'native/ios26-video/Test/clock-probe-owner.cpp';binary=out/'owner'
    commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-I',str(out),str(test),'-o',str(binary)],repo,out/'owner-build.log'))
    commands.append(run([str(binary)],repo,out/'owner-run.log'))
    spec=json.loads((repo/'native/ios26-video/INTERFACE-SOURCES.json').read_text())
    item=next(x for x in spec['public_files'] if x['path'].endswith('/videocc-pineapple.c'))
    public=Path(item['path']);assert pin(public)['sha256']==item['sha256']
    source=public.read_text();start=source.index('static int video_cc_pineapple_fixup(')
    body=source[start:source.index('static int video_cc_pineapple_probe(',start)]
    offset=re.search(r'u32 offset = (0x[0-9a-f]+);',body).group(1)
    assert offset=='0x8150'
    calls='\n'.join(re.findall(r'\tregmap_update_bits\(regmap,.*?;',body))
    assert len(calls.splitlines())==3
    generated=out/'source-fixup.cpp'
    generated.write_text('''#include <array>
#include <vector>
#include <cstdint>
#include <cassert>
#include <cstdio>
#include "ZornVideoPllConfiguration.h"
#define BIT(x) (1u<<(x))
struct Bus {
    std::array<uint32_t,16384> words{};
    std::vector<std::array<uint32_t,3>> events;
    bool fits(uint32_t at)const{return !(at&3u) && at<0x10000;}
    void update(uint32_t at,uint32_t mask,uint32_t value){assert(fits(at));
        events.push_back({at,mask,value});words[at/4]=(words[at/4]&~mask)|(value&mask);}
};
int regmap_update_bits(Bus *bus,uint32_t at,uint32_t mask,uint32_t value){bus->update(at,mask,value);return 0;}
int source(Bus &bus){auto *regmap=&bus;uint32_t offset='''+offset+';\n'+calls+'''
return 0;}
int main(){uint32_t seed=0x8650;
    for(unsigned i=0;i<64;++i){Bus a,b;
        for(auto &word:a.words){seed=seed*1664525u+1013904223u;word=seed;}b.words=a.words;
        assert(source(a)==0 && ZornVideoPll::keepControllerClocks(b));
        assert(a.words==b.words && a.events==b.events);
    }
    puts("PASS pineapple-v2 source fixup: exact calls and unrelated bits preserved");
}
''')
    binary=out/'fixup'
    commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-I',str(repo/'native/video/board'),str(generated),'-o',str(binary)],repo,out/'fixup-build.log'))
    commands.append(run([str(binary)],repo,out/'fixup-run.log'))
    result=dict(passed=True,vidc_binding=binding,iris33_power_source=power_source,commands=commands,inputs=[pin(p) for p in [header,test,public,generated,
        repo/'native/ios26-video/IRIS33-POWER-SOURCES.json',repo/'native/ios26-video/IrisGdsc26.cpp',
        repo/'native/ios26-video/IrisGdsc26.h',repo/'native/video/IrisGdsc.h',
        repo/'native/ios26-video/IrisClockProbeOwner26.inc',repo/'native/ios26-video/IrisInterruptOwner26.inc',
        out/'VidcRegisterReference.h',repo/'native/video/board/ZornIrisRegisters.h',
        repo/'native/ios26-video/Test/resource-fixture.h',repo/'native/ios26-video/IrisVidcReset26.cpp',repo/'native/ios26-video/IrisVidcReset26.h',repo/'native/video/board/ZornVideoPllConfiguration.h',Path(__file__).resolve()]],
        hardware_qualified=False,limits='Source fixup calls under synthetic regmap; production board body with fault-injected interface/config/CCF boundaries. Native registration/hardware not executed.')
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n');return result
