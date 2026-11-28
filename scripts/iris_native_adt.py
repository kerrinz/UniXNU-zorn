"""Project K80 video resources and their GIC interrupt into a separate native ADT."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import sys

REPO = Path(__file__).resolve().parents[1]


def pin(path):
    path = Path(path).resolve()
    return dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def require(ok, message):
    if not ok:
        raise ValueError(message)


def load_sources():
    path = REPO / 'native/ios26-video/ADT-SOURCES.json'
    spec = json.loads(path.read_text())
    for key in ('producer', 'codec', 'recovery_fdt', 'base_adt'):
        require(pin(spec[key]['path']) == spec[key], 'changed input: ' + key)
    producer = Path(spec['producer']['path'])
    sys.path.insert(0, str(producer.parents[1]))
    from unixnu import devicetree
    require(Path(devicetree.__file__).resolve() == producer, 'unexpected ADT producer')
    loader = importlib.util.spec_from_file_location('iris_adt_codec', spec['codec']['path'])
    codec = importlib.util.module_from_spec(loader)
    loader.loader.exec_module(codec)
    return spec, devicetree, codec


def native_index(tree):
    paths, handles = {}, {}

    def walk(node, path):
        properties = dict(node[0])
        require(len(properties) == len(node[0]), 'duplicate ADT property')
        require(path not in paths, 'duplicate ADT path')
        paths[path] = node
        if b'phandle' in properties:
            raw = properties[b'phandle']
            require(len(raw) == 4, 'invalid native phandle width')
            handle = int.from_bytes(raw, 'little')
            require(handle and handle not in handles, 'duplicate/zero native phandle')
            handles[handle] = path
        for child in node[1]:
            raw = dict(child[0]).get(b'name', b'')
            require(raw.endswith(b'\0') and raw.count(b'\0') == 1, 'invalid native node name')
            walk(child, path.rstrip('/') + '/' + raw[:-1].decode())

    walk(tree, '/')
    return paths, handles


def vidc_interrupt_controller(spec, dt, paths, sources, handles):
    source = sources[spec['fdt']]
    native = dict(paths[spec['adt']][0])
    bus = dict(paths['/arm-io'][0])
    require(source.enabled() and source.strings('compatible') == ['arm,gic-v3'] and
            native.get(b'compatible') == source.properties['compatible'] and
            native.get(b'status', b'okay\0') in (b'okay\0', b'ok\0'), 'GIC identity')
    require(source.properties.get('interrupt-controller') == native.get(b'interrupt-controller') == b'' and
            source.scalar('#interrupt-cells') == 3 and native.get(b'#interrupt-cells') == struct.pack('<I', 3),
            'GIC interrupt cells')
    # ArmCpu adds the SoC base to its two 64-bit offset/length pairs.
    ranges = bus.get(b'ranges', b'')
    regs = native.get(b'reg', b'')
    require(len(ranges) == 24 and len(regs) == 32, 'GIC register geometry')
    child, parent, span = struct.unpack('<QQQ', ranges)
    require(child == 0 and parent + span <= 1 << 64, 'GIC bus range')
    physical = []
    for offset, size in struct.iter_unpack('<QQ', regs):
        require(size and offset + size <= span, 'GIC register outside arm-io')
        physical.append((parent + offset, size))
    converted = dict(dt.hardware_properties(source, handles))
    require(physical == list(struct.iter_unpack('<QQ', converted['reg'])), 'GIC physical registers')
    return source.scalar('phandle')


def project(spec, dt, codec, base, fdt):
    tree = codec.parse_adt(base)
    paths, native_handles = native_index(tree)
    source = dt.read_fdt(fdt)
    sources, handles = {}, {}

    def walk(node, path):
        sources[path] = node
        if 'phandle' in node.properties:
            handle = node.scalar('phandle')
            require(handle and handle not in handles, 'duplicate/zero FDT phandle')
            handles[handle] = node
        for child in node.children:
            walk(child, path.rstrip('/') + '/' + child.name)

    walk(source, '/')
    remap, anchors = {}, []
    for anchor in spec['anchors']:
        node, native = sources[anchor['fdt']], dict(paths[anchor['adt']][0])
        converted = dict(dt.hardware_properties(node, handles))
        # Identity comes from the exact native tree, including its real handles.
        # Do not import Android's provider numbers into the Darwin namespace.
        for key in ('compatible', 'reg', '#clock-cells', 'clock-frequency'):
            if key in converted:
                require(native.get(key.encode()) == converted[key], 'anchor mismatch: ' + key)
        if 'regulator-name' in node.properties:
            require(native.get(b'regulator-name') == node.properties['regulator-name'], 'regulator identity')
        old = node.scalar('phandle')
        new = int.from_bytes(native[b'phandle'], 'little')
        require(old not in remap, 'duplicate anchor')
        remap[old] = new
        anchors.append(dict(**anchor, fdt_handle=old, native_handle=new))
    next_handle = max(native_handles) + 1
    for item in spec['nodes']:
        require(item['adt'] not in paths and item['adt'].count('/') == 1, 'native resource already exists')
        require(next_handle < 0xffffffff, 'native handle exhaustion')
        old = sources[item['fdt']].scalar('phandle')
        require(old not in remap, 'duplicate resource source')
        remap[old] = next_handle
        next_handle += 1
    controller = spec['interrupt_controller']
    gic_path = controller['adt']
    gic_source = vidc_interrupt_controller(controller, dt, paths, sources, handles)
    gic_props = paths[gic_path][0]
    new_gic_handle = b'phandle' not in dict(gic_props)
    if new_gic_handle:
        require(next_handle < 0xffffffff, 'GIC handle exhaustion')
        gic_props.append((b'phandle', struct.pack('<I', next_handle)))
    gic_handle = dict(gic_props)[b'phandle']
    # IODeviceTreeSupport::AddPHandle indexes AAPL,phandle, while the
    # UniXNU producer uses phandle for its native reference namespace.
    for path, entry in paths.items():
        alias = dict(entry[0]).get(b'AAPL,phandle')
        require(alias is None or (len(alias) == 4 and
                ((alias == gic_handle) == (path == gic_path))), 'conflicting Darwin GIC handle')
    new_gic_alias = b'AAPL,phandle' not in dict(gic_props)
    if new_gic_alias:
        gic_props.append((b'AAPL,phandle', gic_handle))
    extras = {'reg-name': 'string', 'regulator-name': 'string', 'status': 'string',
              'vcodec-supply': 'reference', 'iris-ctl-supply': 'reference',
              '#reset-cells': 'scalar', 'vdd_mm-supply': 'reference',
              'vdd_mxc-supply': 'reference', 'parent-supply': 'reference',
              'qcom,retain-regs': 'flag', 'qcom,support-cfg-gdscr': 'flag',
              'qcom,support-hw-trigger': 'flag'}
    added = []
    for item in spec['nodes']:
        node = sources[item['fdt']]
        require(node.enabled(), 'disabled source resource')
        if item['adt'] == '/videocc':
            policy = {'protected-clocks', 'qcom,critical-clocks', 'qcom,critical-devices'}
            require(not policy.intersection(node.properties), 'unsupported VIDEOCC provider clock policy')
        converted = dict(dt.hardware_properties(node, handles))
        if item['adt'] == '/vidc':
            require(node.strings('compatible') == ['qcom,sm8650-vidc-v2'], 'VIDC identity')
            require(converted.get('reg') == struct.pack('<QQ', 0xaa00000, 0xf0000), 'VIDC register window')
            require(converted.get('interrupt-parent') == struct.pack('<I', gic_source) and
                    node.cells('interrupts') == [0, 174, 4], 'VIDC GIC interrupt')
            converted = {key: converted[key] for key in ('compatible', 'reg', 'clock-names', 'interrupts')}
            converted['interrupt-parent'] = gic_handle
            regs = node.cells('resets')
            names = node.strings('reset-names')
            require(len(regs) == 2 * len(names) and len(names) == 4, 'VIDC reset specifiers')
            translated = []
            for old, index in zip(regs[::2], regs[1::2]):
                require(old in remap and handles[old].scalar('#reset-cells') == 1, 'VIDC reset provider')
                translated.extend((remap[old], index))
            converted['resets'] = struct.pack(f'<{len(translated)}I', *translated)
            converted['reset-names'] = node.properties['reset-names']
            properties = {key: node.properties[key] for key in ('status','iris-ctl-supply','vcodec-supply')}
        else:
            properties = node.properties
        for key, raw in properties.items():
            if key in extras:
                kind = extras[key]
                if kind == 'string':
                    node.strings(key)
                    converted[key] = raw
                elif kind == 'flag':
                    require(not raw, 'nonempty source flag')
                    converted[key] = raw
                elif kind == 'scalar':
                    converted[key] = struct.pack('<I', node.scalar(key))
                else:
                    converted[key] = struct.pack('<I', remap[node.scalar(key)])
            else:
                require(key in converted, 'unprojected source property: ' + key)
        cells, at, translated = node.cells('clocks'), 0, []
        while at < len(cells):
            old = cells[at]
            width = handles[old].scalar('#clock-cells')
            require(at + 1 + width <= len(cells), 'truncated clock specifier')
            translated += [remap[old], *cells[at + 1:at + 1 + width]]
            at += 1 + width
        converted['clocks'] = struct.pack(f'<{len(translated)}I', *translated)
        converted['phandle'] = struct.pack('<I', remap[node.scalar('phandle')])
        properties = [(b'name', item['adt'][1:].encode() + b'\0')]
        properties += [(key.encode(), value) for key, value in converted.items()]
        output = [properties, []]
        tree[1].append(output)
        added.append(dict(**item, fdt_handle=node.scalar('phandle'), native_handle=remap[node.scalar('phandle')],
                          properties={k.decode(): v.hex() for k, v in properties}))
    result = codec.emit(tree)
    decoded = codec.parse_adt(result)
    result_paths, result_handles = native_index(decoded)
    irq_parent = dict(result_paths['/vidc'][0])[b'interrupt-parent']
    require(result_handles[int.from_bytes(irq_parent, 'little')] == gic_path, 'unresolved VIDC GIC')
    if new_gic_alias:
        result_paths[gic_path][0].remove((b'AAPL,phandle', gic_handle))
    if new_gic_handle:
        result_paths[gic_path][0].remove((b'phandle', gic_handle))
    del decoded[1][-len(added):]
    require(codec.emit(decoded) == base, 'pre-existing ADT changed')
    return result, dict(anchors=anchors, added=added, gic_path=gic_path,
                        added_gic_phandle=new_gic_handle, added_darwin_gic_alias=new_gic_alias, base_reconstructed_byte_identical=True)


def fixture_header(codec, blob):
    paths, _ = native_index(codec.parse_adt(blob))
    nodes = [('/videocc', 'clock'), ('/video-mvs0c-gdsc', 'gdsc'),
             ('/soc/rsc/drv/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level', 'suppliers[0]'),
             ('/soc/rsc/drv/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-level', 'suppliers[1]'),
             ('/soc/rsc/drv/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-mmcx-voter-level', 'suppliers[2]')]
    lines = ['// Exact generated native ADT properties; host services remain synthetic.',
             'static void loadActualAdtFixture(IOService &clock,IOService &gdsc,IOService *suppliers) {']
    for path, variable in nodes:
        lines.append(f'    {variable}.properties.clear();')
        for key, value in paths[path][0]:
            values = ','.join(str(b) for b in value)
            lines.append(f'    {variable}.properties[{json.dumps(key.decode())}].data={{{values}}};')
    return '\n'.join([*lines, '}', ''])


def resource_header(codec, blob):
    paths, _ = native_index(codec.parse_adt(blob))
    names = ('videocc', 'video-mvs0c-gdsc', 'video-mvs0-gdsc', 'vidc')
    lines = ['// Exact native DT inputs; identity only, not a hardware grant.',
             'namespace IrisVideoDt26 {',
             'struct Property {const char *key;const uint8_t *bytes;size_t count;};',
             'struct Node {const char *path;const Property *properties;size_t count;};']
    # Check the existing interrupt provider and its translating bus without
    # promoting either of them to a new platform device.
    anchor_keys = {
        'arm-io': (b'#address-cells', b'#size-cells', b'ranges'),
        'arm-io/gic': (b'compatible', b'interrupt-controller', b'#interrupt-cells', b'reg', b'phandle', b'AAPL,phandle')
    }
    alias = int.from_bytes(dict(paths['/arm-io/gic'][0])[b'AAPL,phandle'], 'little')
    lines.append(f'constexpr char interruptControllerName[]="IOInterruptController{alias:08X}";')
    all_names = (*names, *anchor_keys)
    for i, name in enumerate(all_names):
        properties = paths['/' + name][0]
        if name in anchor_keys:
            native = dict(properties)
            properties = [(key, native[key]) for key in anchor_keys[name]]
        for j, (_, value) in enumerate(properties):
            values = ','.join(str(b) for b in value) if value else '0'
            lines.append(f'constexpr uint8_t bytes_{i}_{j}[]={{{values}}};')
        lines.append(f'constexpr Property properties_{i}[]={{')
        for j, (key, value) in enumerate(properties):
            lines.append(f'{{{json.dumps(key.decode())},bytes_{i}_{j},{len(value)}u}},')
        lines.append('};')
    for group, group_names in (('nodes', names), ('irqAncestors', anchor_keys)):
        lines.append(f'constexpr Node {group}[]={{')
        for name in group_names:
            i = all_names.index(name)
            lines.append(f'{{"{name}",properties_{i},sizeof(properties_{i})/sizeof(Property)}},')
        lines.append('};')
    return '\n'.join([*lines, '}', ''])


def prepare(out):
    spec, dt, codec = load_sources()
    out.mkdir(parents=True, exist_ok=False)
    base, fdt = (Path(spec[k]['path']).read_bytes() for k in ('base_adt', 'recovery_fdt'))
    result, details = project(spec, dt, codec, base, fdt)
    path = out / 'kernel.video.adt'
    path.write_bytes(result)
    fixture = out / 'native-adt-fixture.h'
    fixture.write_text(fixture_header(codec, result))
    resources = out / 'IrisVideoDtProperties26.inc'
    resources.write_text(resource_header(codec, result))
    # Invalid native identities are rejected before any candidate is accepted.
    candidate_paths, _ = native_index(codec.parse_adt(result))
    gic_alias = dict(candidate_paths[spec['interrupt_controller']['adt']][0])[b'AAPL,phandle']
    rejected = []
    for label in ('native-handle-collision', 'native-clock-cells', 'native-reg-width', 'already-present',
                  'gic-wrong-physical', 'gic-wrong-cells', 'gic-truncated-range', 'darwin-gic-alias-collision'):
        tree = codec.parse_adt(base)
        paths, _ = native_index(tree)
        key, value, path_to_change = b'phandle', struct.pack('<I', 15), '/gcc'
        if label == 'native-clock-cells':
            key, value = b'#clock-cells', struct.pack('<I', 0)
        elif label == 'native-reg-width':
            key, value = b'reg', struct.pack('>II', 0x100000, 0x1f4200)
        elif label == 'gic-wrong-physical':
            path_to_change, key, value = '/arm-io/gic', b'reg', struct.pack('<QQQQ', 0x16110000, 0x10000, 0x16180000, 0x200000)
        elif label == 'gic-wrong-cells':
            path_to_change, key, value = '/arm-io/gic', b'#interrupt-cells', struct.pack('<I', 1)
        elif label == 'gic-truncated-range':
            path_to_change, key, value = '/arm-io', b'ranges', struct.pack('<QQQ', 0, 0x1000000, 0x16180004)
        elif label == 'darwin-gic-alias-collision':
            paths['/gcc'][0].append((b'AAPL,phandle', gic_alias))
        elif label == 'already-present':
            tree[1].append([[(b'name', b'videocc\0')], []])
        if label not in ('already-present', 'darwin-gic-alias-collision'):
            node = paths[path_to_change]
            node[0] = [(k, value if k == key else v) for k, v in node[0]]
        try:
            project(spec, dt, codec, codec.emit(tree), fdt)
        except ValueError:
            rejected.append(label)
        else:
            raise AssertionError('invalid input accepted: ' + label)
    receipt = dict(passed=True, inputs=spec, script=pin(__file__), artifact=pin(path), fixture=pin(fixture), resource_header=pin(resources),
                   **details, rejected=rejected, selected_for_boot=False, phone_access=False)
    (out / 'result.json').write_text(json.dumps(receipt, indent=2) + '\n')
    return path, fixture, out / 'result.json'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    paths = prepare(args.out.resolve())
    print(json.dumps(dict(zip(('adt', 'fixture', 'receipt'), map(str, paths)))))
