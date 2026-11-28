"""Validate the selected K80 GDSC branch against retained public source and DT."""
import json
from pathlib import Path
import sys


def check_gdsc(repo, out, run, pin):
    directory = repo / 'native/video'
    manifest = directory / 'POWER-SOURCES.json'
    spec = json.loads(manifest.read_text())
    source = directory / spec['retained_path']
    assert pin(source)['sha256'] == spec['sha256'], 'GDSC source mismatch'
    fdt = Path(spec['board_evidence']['path'])
    assert pin(fdt)['sha256'] == spec['board_evidence']['sha256'], 'GDSC DT mismatch'
    sys.path.insert(0, str(repo.parent / 'UniXNU/scripts'))
    from unixnu.devicetree import read_fdt
    root = read_fdt(fdt.read_bytes())
    nodes = {}
    def visit(n, parent):
        path = parent + '/' + n.name if n.name else ''
        nodes[path] = n
        for child in n.children:
            visit(child, path)
    visit(root, '')
    projection = []
    for key, expected in spec['selected_properties'].items():
        node = nodes[expected['path']]
        assert node.strings('compatible') == ['qcom,gdsc'] and node.enabled()
        assert node.cells('reg') == expected['reg']
        assert node.cells('clocks') == expected['clock_specifier']
        assert node.scalar('parent-supply') == expected['parent_phandle']
        for field, value in [('qcom,retain-regs', expected['retain_regs']),
                             ('qcom,support-cfg-gdscr', expected['cfg_gdscr']),
                             ('qcom,support-hw-trigger', expected['supports_hw_trigger'])]:
            assert (field in node.properties) == value, field
        for field in spec['absent_properties']:
            assert field not in node.properties, field
        parents = [path for path, n in nodes.items() if n.cells('phandle') == [expected['parent_phandle']]]
        assert len(parents) == 1
        projection.append(dict(domain=key, path=expected['path'], parent=parents[0],
                               properties={k: v.hex() for k, v in node.properties.items()}))
    (out / 'gdsc-fdt.json').write_text(json.dumps(projection, indent=2) + '\n')
    text = source.read_text()
    # Bodies are retained verbatim, including the unselected branches. The host
    # fixture traps calls into absent branch backends instead of returning0.
    spans = [
        ('static inline u32 gdsc_mb(', 'static int gdsc_init_is_enabled('),
        ('static int gdsc_init_is_enabled(', 'static int gdsc_is_enabled('),
        ('static int gdsc_enable(', 'static int gdsc_init_hw_ctrl_mode('),
        ('static int gdsc_init_hw_ctrl_mode(', 'static unsigned int gdsc_get_mode('),
        ('static int gdsc_set_mode(', 'static const struct regulator_ops gdsc_ops'),
    ]
    reference = text[text.index('/* GDSCR */'):text.index('struct collapse_vote {')]
    reference += '\nenum gdscr_status { DISABLED, ENABLED };\n'
    for begin, end in spans:
        assert text.count(begin) == text.count(end) == 1
        reference += text[text.index(begin):text.index(end)]
    (out / 'gdsc-reference.inc').write_text(reference)
    test = directory / 'Test/iris-gdsc.cpp'
    binary = out / 'check-gdsc'
    commands = [run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                     '-I', str(out), str(test), '-o', str(binary)], repo, out / 'gdsc-build.log'),
                run([str(binary)], repo, out / 'gdsc-run.log')]
    inputs = [pin(p) for p in [Path(__file__).resolve(), manifest, source, fdt, test,
                               directory / 'IrisGdsc.h']]
    return commands, inputs
