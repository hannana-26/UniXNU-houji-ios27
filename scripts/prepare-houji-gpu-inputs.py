#!/usr/bin/env python3
"""Turn the downstream (KGSL) GPU nodes of dts/houji.dts into the mainline-form platform record the GMU/SMMU/vote generators use.

houji.dts carries Qualcomm's downstream layout (qcom,kgsl-3d0, qcom,gen7-gmu, kgsl-smmu, qcom,gpu-pwrlevel-bins), not the mainline
gpu/gmu/iommu nodes sheng's audit-adreno-platform.py reads. This script parses the DTS text (no dtc needed), checks every value the
generators depend on and writes build/adreno-firmware/houji-platform.json. Source evidence only; nothing is read from hardware.

Window convention: the GMU core window starts at the mainline base 0x3d6a000 (sm8550/sm8650 gmu@3d6a000), not at the downstream
0x3d68000. Mainline's a6xx_gmu.xml offsets are GPU-relative words, and ShengGmu.c, NativeAdrenoService.cpp and NativeAdrenoTimer.cpp
subtract SHENG_GMU_CORE_GPU_DELTA = 0x6a000 from them. The downstream window 0x3d68000/0x37000 ends at 0x3d9f000, so the mainline window
is 0x3d6a000/0x35000, the same size as sm8550's.

Pwrlevel bin: the downstream table has four bins chosen by the speed_bin fuse, which is not known for this phone. Bin 0
(qcom,gpu-pwrlevels-0) is used unless HOUJI_GPU_PWRLEVELS=<index> selects another. Every bin's lowest level is 231 MHz.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
CHIP_ID = 0x43051401
GMU_BASE = 0x3d6a000
GPU_BASE = 0x3d00000
TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|<[^>]*>|\[[^\]]*\]|[{};=]|[^\s{};=<>"\[\]]+', re.S)


def fail(message):
    raise SystemExit('FAIL: ' + message)


def require(value, message):
    if not value:
        fail(message)


class Node:
    def __init__(self, name, parent=None):
        self.name, self.parent, self.props, self.children = name, parent, {}, []

    def path(self):
        if self.parent is None:
            return '/'
        parent = self.parent.path()
        return (parent if parent != '/' else '') + '/' + self.name

    def walk(self):
        yield self
        for child in self.children:
            yield from child.walk()

    def child(self, name):
        hits = [c for c in self.children if c.name == name]
        return hits[0] if len(hits) == 1 else None

    def has(self, key):
        return key in self.props

    def cells(self, key):
        values = []
        for kind, value in self.props.get(key, []):
            if kind != 'cells':
                fail(f'{self.path()}: {key} is not a cell list')
            values += value
        return values

    def one(self, key):
        values = self.cells(key)
        require(len(values) == 1, f'{self.path()}: {key} needs one cell')
        return values[0]

    def strings(self, key):
        values = []
        for kind, value in self.props.get(key, []):
            if kind != 'strings':
                fail(f'{self.path()}: {key} is not a string list')
            values += value
        return values

    def scalar_cells(self, key, default):
        return self.one(key) if key in self.props else default


def unescape(text):
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if c == '\\' and i + 1 < len(text):
            n = text[i + 1]
            if n == 'x':
                out.append(chr(int(text[i + 2:i + 4], 16)))
                i += 4
                continue
            out.append({'0': '\0', 'n': '\n', 't': '\t', 'r': '\r'}.get(n, n))
            i += 2
            continue
        out.append(c)
        i += 1
    return ''.join(out)


def parse(text):
    tokens = [t for t in TOKEN.findall(text) if not t.startswith('//') and not t.startswith('/*')]
    root, stack, i = None, [], 0
    while i < len(tokens):
        t = tokens[i]
        if t in ('/dts-v1/', '/plugin/') and tokens[i + 1] == ';':
            i += 2
            continue
        if t == '}':
            require(stack and tokens[i + 1] == ';', 'unbalanced node close')
            stack.pop()
            i += 2
            continue
        if tokens[i + 1] == '{':
            node = Node(t, stack[-1] if stack else None)
            if stack:
                stack[-1].children.append(node)
            else:
                require(t == '/' and root is None, 'one root node expected')
                root = node
            stack.append(node)
            i += 2
            continue
        require(stack, 'property outside a node: ' + t)
        if tokens[i + 1] == ';':
            stack[-1].props[t] = []
            i += 2
            continue
        require(tokens[i + 1] == '=', f'unexpected token after {t}')
        i += 2
        values = []
        while True:
            v = tokens[i]
            if v.startswith('<'):
                values.append(('cells', [int(x, 0) for x in v[1:-1].split()]))
            elif v.startswith('"'):
                strings = unescape(v[1:-1]).split('\0')
                values.append(('strings', strings))
            elif v.startswith('['):
                values.append(('bytes', bytes.fromhex(''.join(v[1:-1].split()))))
            else:
                fail(f'unsupported value {v!r} for {t}')
            i += 1
            if tokens[i] == ',':
                i += 1
                continue
            require(tokens[i] == ';', f'{t}: missing ;')
            i += 1
            break
        stack[-1].props[t] = values
    require(root is not None and not stack, 'incomplete DTS')
    return root


def physical(node, address):
    bus = node.parent
    while bus is not None and bus.parent is not None:
        if 'ranges' not in bus.props:
            fail(f'{bus.path()}: no ranges')
        cells = bus.cells('ranges')
        if cells:
            child_n = bus.scalar_cells('#address-cells', 2)
            parent_n = bus.parent.scalar_cells('#address-cells', 2)
            size_n = bus.scalar_cells('#size-cells', 1)
            width = child_n + parent_n + size_n
            hits = []
            for k in range(0, len(cells), width):
                child = number(cells[k:k + child_n])
                parent = number(cells[k + child_n:k + child_n + parent_n])
                length = number(cells[k + child_n + parent_n:k + width])
                if child <= address < child + length:
                    hits.append(parent + address - child)
            require(len(hits) == 1, f'{bus.path()}: no unique translation for {address:#x}')
            address = hits[0]
        bus = bus.parent
    return address


def number(cells):
    value = 0
    for cell in cells:
        value = value << 32 | cell
    return value


def ranges(node):
    bus = node.parent
    a, s = bus.scalar_cells('#address-cells', 2), bus.scalar_cells('#size-cells', 1)
    cells = node.cells('reg')
    require(cells and len(cells) % (a + s) == 0, f'{node.path()}: malformed reg')
    out = []
    for k in range(0, len(cells), a + s):
        base, size = number(cells[k:k + a]), number(cells[k + a:k + a + s])
        out.append(dict(base=physical(node, base), bytes=size))
    return out


def named(node):
    names, regions = node.strings('reg-names'), ranges(node)
    require(len(names) == len(regions) and len(set(names)) == len(names), f'{node.path()}: reg-names do not bind reg')
    return dict(zip(names, regions))


def device_dir():
    value = os.environ.get('UNIXNU_DEVICE')
    return Path(value).resolve() if value else ROOT


def sha(data):
    return hashlib.sha256(data).hexdigest()


def crosscheck(captured, gpu, gmu, smmu):
    """Compare raw cell values against nian0114's live-FDT capture of this phone (when it is present locally)."""
    nodes = captured['nodes']
    pairs = [(gpu, '/soc/qcom,kgsl-3d0@3d00000', ['reg', 'qcom,chipid', 'qcom,bus-table-ddr', 'interrupts']),
             (gmu, '/soc/qcom,gmu@3d69000', ['reg', 'qcom,gmu-freq-table', 'iommus', 'interrupts']),
             (smmu, '/soc/kgsl-smmu@3da0000', ['reg', '#iommu-cells', 'qcom,actlr'])]
    checked = 0
    for node, path, keys in pairs:
        record = nodes.get(path)
        require(record is not None, 'captured board lacks ' + path)
        for key in keys:
            require(node.cells(key) == record[key], f'{path} {key} differs from the live-FDT capture')
            checked += 1
        require(node.strings('compatible') == record['compatible'], f'{path} compatible differs from the live-FDT capture')
        checked += 1
    require(gpu.strings('reg-names') == nodes['/soc/qcom,kgsl-3d0@3d00000']['reg-names'] and
            gmu.strings('reg-names') == nodes['/soc/qcom,gmu@3d69000']['reg-names'], 'reg-names differ from the live-FDT capture')
    return checked + 2


def prepare():
    dts = Path(os.environ.get('HOUJI_GPU_DTS') or device_dir() / 'dts/houji.dts')
    data = dts.read_bytes()
    root = parse(data.decode())
    nodes = list(root.walk())
    handles = {n.one('phandle'): n for n in nodes if n.has('phandle')}

    def by_compatible(value):
        hits = [n for n in nodes if value in n.strings('compatible')]
        require(len(hits) == 1, f'expected one node compatible with {value}, found {len(hits)}')
        return hits[0]

    gpu = by_compatible('qcom,kgsl-3d0')
    gmu = by_compatible('qcom,gen7-gmu')
    smmu = by_compatible('qcom,adreno-smmu')
    kgsl_iommu = by_compatible('qcom,kgsl-smmu-v2')
    gpucc = by_compatible('qcom,pineapple-gpucc')
    cmd_db = by_compatible('qcom,cmd-db')

    require(gpu.strings('status') in (['ok'], ['okay']), 'GPU node is not enabled')
    require(gpu.one('qcom,chipid') == CHIP_ID, 'GPU chip id is not 0x43051401')
    require('qcom,adreno-gpu-gen7-9-1' in gpu.strings('compatible'), 'GPU is not the gen7-9-1 (A750) KGSL node')
    gpu_regs, gmu_regs = named(gpu), named(gmu)
    for name in ('kgsl_3d0_reg_memory', 'rscc', 'cx_misc'):
        require(name in gpu_regs, 'GPU node lacks ' + name)
    for name in ('gmu', 'gmu_pdc'):
        require(name in gmu_regs, 'GMU node lacks ' + name)
    require(gpu_regs['kgsl_3d0_reg_memory'] == dict(base=GPU_BASE, bytes=0x40000), 'GPU register window differs')

    downstream = gmu_regs['gmu']
    end = downstream['base'] + downstream['bytes']
    require(downstream['base'] <= GMU_BASE < end, 'downstream GMU window does not contain 0x3d6a000')
    windows = {
        'gmu': dict(base=GMU_BASE, bytes=end - GMU_BASE, source='gmu node reg "gmu" %#x/%#x, started at the mainline base'
                    % (downstream['base'], downstream['bytes'])),
        'rscc': dict(gpu_regs['rscc'], source='kgsl-3d0 reg "rscc"'),
        'gmu_pdc': dict(gmu_regs['gmu_pdc'], source='gmu node reg "gmu_pdc"'),
        'kgsl_3d0_reg_memory': dict(gpu_regs['kgsl_3d0_reg_memory'], source='kgsl-3d0 reg "kgsl_3d0_reg_memory"'),
        # Mainline cx_mem is the first 0x1000 of the downstream cx_misc block (sm8550/sm8650 gpu reg <0x3d9e000 0x1000>); the board
        # probe maps that size and ShengGmu.c requires the mapped size to equal this one. CX_MISC_SW_FUSE_VALUE (+0x400) is inside.
        'cx_mem': dict(base=gpu_regs['cx_misc']['base'], bytes=0x1000,
                       source='kgsl-3d0 reg "cx_misc" %#x/%#x, mainline cx_mem size' % (gpu_regs['cx_misc']['base'], gpu_regs['cx_misc']['bytes'])),
    }
    require(gpu_regs['cx_misc']['bytes'] >= 0x1000 and gpu_regs['cx_misc']['base'] == 0x3d9e000, 'cx_misc block differs')
    require(windows['gmu']['bytes'] == 0x35000, 'mainline GMU window is not 0x35000 bytes')
    delta = GMU_BASE - GPU_BASE
    require(delta == 0x6a000, 'CORE_GPU_DELTA is not 0x6a000')
    # The three fixed core-window users of the driver: CM3_SYSRESET, the AO counter and the AHB fence (word offsets of a6xx_gmu.xml).
    for word, label in ((0x1f800, 'GMU_CM3_SYSRESET'), (0x1f888, 'GMU_ALWAYS_ON_COUNTER_L'), (0x23b14, 'GMU_AHB_FENCE_STATUS_CLR')):
        require(0 <= word * 4 - delta < windows['gmu']['bytes'], label + ' falls outside the GMU window')

    smmu_regs = named(smmu)
    require(smmu_regs['base'] == dict(base=0x3da0000, bytes=0x40000), 'adreno SMMU window differs')
    require(smmu.one('#iommu-cells') == 2, 'adreno SMMU #iommu-cells is not 2')
    smmu_handle = smmu.one('phandle')
    banks = {}
    for child in kgsl_iommu.children:
        if 'qcom,smmu-kgsl-cb' in child.strings('compatible'):
            spec = child.cells('iommus')
            require(len(spec) == 3 and spec[0] == smmu_handle, f'{child.path()}: iommus do not bind the adreno SMMU')
            banks[child.name] = spec[1]
    require({'gfx3d_user', 'gfx3d_lpac', 'gfx3d_secure'} <= set(banks), 'KGSL context banks incomplete')
    gpu_streams = [banks['gfx3d_user'], banks['gfx3d_lpac']]
    gmu_spec = gmu.cells('iommus')
    require(len(gmu_spec) == 3 and gmu_spec[0] == smmu_handle, 'GMU iommus do not bind the adreno SMMU')
    require(gpu_streams == [0, 1] and gmu_spec[1] == 5, 'GPU/GMU stream IDs are not 0,1 / 5')

    zap = gpu.child('zap-shader')
    require(zap is not None, 'no zap-shader node')
    reserved = handles.get(zap.one('memory-region'))
    require(reserved is not None and reserved.has('no-map'), 'zap memory-region does not resolve to a no-map reservation')
    zap_range = ranges(reserved)
    require(zap_range == [dict(base=0x9b09a000, bytes=0x2000)], 'zap reservation is not 0x9b09a000/0x2000')
    db_range = ranges(cmd_db)
    require(cmd_db.has('no-map') and len(db_range) == 1, 'command-db reservation format differs')
    require(db_range[0]['base'] == 0x81c60000, 'command-db is not at 0x81c60000')

    bus = gpu.cells('qcom,bus-table-ddr')
    require(bus and bus[0] == 0 and bus == sorted(bus), 'bus-table-ddr is not an ascending kBps table')
    container = gpu.child('qcom,gpu-pwrlevel-bins')
    require(container is not None, 'no qcom,gpu-pwrlevel-bins')
    bins = []
    for child in container.children:
        m = re.fullmatch(r'qcom,gpu-pwrlevels-(\d+)', child.name)
        if not m:
            continue
        levels = []
        for level in child.children:
            if not level.name.startswith('qcom,gpu-pwrlevel@'):
                continue
            index = level.one('reg')
            bus_index = level.one('qcom,bus-freq')
            require(0 <= bus_index < len(bus), f'{level.path()}: bus-freq outside bus-table-ddr')
            levels.append(dict(pwrlevel=index, hz=level.one('qcom,gpu-freq'), level=level.one('qcom,level'),
                               bus_index=bus_index, bus_min=level.one('qcom,bus-min'), bus_max=level.one('qcom,bus-max'),
                               kbps=bus[bus_index], acd_present=level.has('qcom,acd-level'),
                               acd=level.one('qcom,acd-level') if level.has('qcom,acd-level') else 0))
        levels.sort(key=lambda e: e['pwrlevel'])
        require([e['pwrlevel'] for e in levels] == list(range(len(levels))), f'{child.path()}: pwrlevels not contiguous')
        bins.append(dict(index=int(m[1]), node=child.path(),
                         speed_bin=child.one('qcom,speed-bin') if child.has('qcom,speed-bin') else None,
                         sku_codes=child.cells('qcom,sku-codes'), initial_pwrlevel=child.one('qcom,initial-pwrlevel'),
                         levels=levels))
    bins.sort(key=lambda b: b['index'])
    require([b['index'] for b in bins] == list(range(len(bins))) and bins, 'pwrlevel bins not contiguous')
    for b in bins:
        lowest = min(b['levels'], key=lambda e: e['hz'])
        require(lowest['hz'] == 231000000, f'bin {b["index"]}: lowest level is not 231 MHz')
    selected = int(os.environ.get('HOUJI_GPU_PWRLEVELS', '0'), 0)
    require(0 <= selected < len(bins), 'HOUJI_GPU_PWRLEVELS outside the available bins')
    gpu_opps = sorted(bins[selected]['levels'], key=lambda e: e['hz'])
    require(len({e['hz'] for e in gpu_opps}) == len(gpu_opps), 'duplicate GPU frequencies')
    require(all(gpu_opps[k]['level'] >= gpu_opps[k - 1]['level'] for k in range(1, len(gpu_opps))), 'nonmonotonic GPU ARC levels')
    require(all(e['kbps'] for e in gpu_opps) and all(0 < e['level'] <= 0xffff for e in gpu_opps), 'unrepresentable GPU level')
    require(len(gpu_opps) + 1 <= 16, 'too many GPU levels for the HFI table')
    table = gmu.cells('qcom,gmu-freq-table')
    require(table and len(table) % 2 == 0, 'qcom,gmu-freq-table malformed')
    gmu_opps = sorted((dict(hz=table[k], level=table[k + 1]) for k in range(0, len(table), 2)), key=lambda e: e['hz'])
    require(len(gmu_opps) + 1 <= 4 and all(0 < e['level'] <= 0xffff for e in gmu_opps), 'GMU levels unrepresentable')

    fuse = handles.get(gpu.one('nvmem-cells')) if gpu.has('nvmem-cells') else None
    speed_bin_fuse = None
    if fuse is not None:
        cell = fuse.cells('reg')
        speed_bin_fuse = dict(node=fuse.path(), byte_offset=cell[0], bytes=cell[1], bits=fuse.cells('bits'),
                              nvmem=ranges(fuse.parent)[0] if fuse.parent.has('reg') else None)

    captured = Path(os.environ.get('HOUJI_CAPTURED_BOARD') or device_dir().parent / 'nian0114-houji/archive/native/gpu/captured-board.json')
    if captured.is_file():
        record = json.loads(captured.read_text())
        cross = dict(path=str(captured), sha256=sha(captured.read_bytes()), live_fdt_sha256=record.get('live_fdt_sha256'),
                     properties_matched=crosscheck(record, gpu, gmu, smmu))
    else:
        cross = None

    platform = dict(
        schema='houji-gpu-platform/1', dts=str(dts), dts_sha256=sha(data), chip_id=CHIP_ID, gpu_model=gpu.strings('qcom,gpu-model'),
        downstream=dict(gpu=gpu.path(), gpu_compatible=gpu.strings('compatible'), gmu=gmu.path(), gmu_compatible=gmu.strings('compatible'),
                        gmu_window=downstream, smmu=smmu.path(), smmu_compatible=smmu.strings('compatible')),
        mainline_form=dict(gpu_compatible=['qcom,adreno-43051401', 'qcom,adreno'], gmu_compatible=['qcom,adreno-gmu-750.1', 'qcom,adreno-gmu']),
        gmu_window_convention=dict(gmu_base=GMU_BASE, gpu_base=GPU_BASE, core_gpu_delta=delta,
                                   downstream_gmu_base=downstream['base'], downstream_gmu_bytes=downstream['bytes']),
        window_names=list(windows), windows=windows,
        resources=dict(
            gpu=dict(node=gpu.path(), reg_names=['kgsl_3d0_reg_memory', 'cx_mem'],
                     ranges=[windows['kgsl_3d0_reg_memory'], windows['cx_mem']]),
            gmu=dict(node=gmu.path(), reg_names=['gmu', 'rscc', 'gmu_pdc'], ranges=[windows['gmu'], windows['rscc'], windows['gmu_pdc']]),
            smmu=dict(node=smmu.path(), compatible=smmu.strings('compatible'), ranges=[smmu_regs['base']], tcu=smmu_regs.get('tcu-base')),
            gpucc=dict(node=gpucc.path(), ranges=ranges(gpucc))),
        gpu_streams=gpu_streams, gmu_stream=gmu_spec[1], secure_stream=banks['gfx3d_secure'], smmu_actlr=smmu.cells('qcom,actlr'),
        interrupts=dict(gpu=gpu.cells('interrupts'), gmu=gmu.cells('interrupts'), gmu_names=gmu.strings('interrupt-names')),
        zap=dict(reservation=reserved.path(), base=zap_range[0]['base'], bytes=zap_range[0]['bytes'], no_map=True,
                 firmware='qcom/sm8650/houji/gen70900_zap.mbn'),
        zap_reserved_bytes=zap_range[0]['bytes'],
        command_db=dict(node=cmd_db.path(), base=db_range[0]['base'], bytes=db_range[0]['bytes'], no_map=True),
        bus_table_ddr_kbps=bus, gmu_perf_ddr_kbps=gmu.one('qcom,gmu-perf-ddr-bw') if gmu.has('qcom,gmu-perf-ddr-bw') else None,
        pwrlevel_bins=[dict({k: v for k, v in b.items() if k != 'levels'}, count=len(b['levels']),
                            min_hz=min(e['hz'] for e in b['levels']), max_hz=max(e['hz'] for e in b['levels'])) for b in bins],
        selected_pwrlevels=selected, selected_by='HOUJI_GPU_PWRLEVELS' if 'HOUJI_GPU_PWRLEVELS' in os.environ else 'default (bin 0)',
        speed_bin_fuse=speed_bin_fuse, opps=dict(gpu=gpu_opps, gmu=gmu_opps), live_capture_crosscheck=cross,
        static_only=True, hardware_registers_observed=False, speed_bin_observed=False, gmu_started=False, gpu_submission_qualified=False)
    out = ROOT / 'build/adreno-firmware'
    out.mkdir(parents=True, exist_ok=True)
    (out / 'houji-platform.json').write_text(json.dumps(platform, indent=2) + '\n')
    print('houji GPU %#x %s: gmu %#x/%#x (downstream %#x/%#x), rscc %#x, pdc %#x, cx %#x/%#x, smmu %#x, streams %s/%d, '
          'zap %#x/%#x, cmd-db %#x/%#x, bin %d: %d levels %d..%d MHz'
          % (CHIP_ID, platform['gpu_model'][0], windows['gmu']['base'], windows['gmu']['bytes'], downstream['base'], downstream['bytes'],
             windows['rscc']['base'], windows['gmu_pdc']['base'], windows['cx_mem']['base'], windows['cx_mem']['bytes'],
             smmu_regs['base']['base'], gpu_streams, gmu_spec[1], zap_range[0]['base'], zap_range[0]['bytes'],
             db_range[0]['base'], db_range[0]['bytes'], selected, len(gpu_opps), gpu_opps[0]['hz'] // 1000000, gpu_opps[-1]['hz'] // 1000000))
    print('PASS: houji downstream GPU/GMU/SMMU/zap/cmd-db/pwrlevel inputs in mainline form'
          + (', %d properties match the live-FDT capture' % cross['properties_matched'] if cross else ' (no live-FDT capture to cross-check)')
          + '; source evidence only')
    return platform


if __name__ == '__main__':
    prepare()
