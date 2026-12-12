#!/usr/bin/env python3
"""Add the GMU kit and firmware planner objects to the NativeAdreno archive, embedding houji's A750 (gen70900) firmware.

sheng's build-adreno740-kits.py with houji's firmware: gmu_gen70900.bin, gen70900_sqe.fw and the Xiaomi-signed gen70900_zap.mbn from
.cache/firmware/houji-gpu (scripts/stage-houji-gpu-firmware.py), each checked against scripts/data/adreno-inputs-houji.json. The
symbols stay the driver's generic ones. Needs the generated build/sheng-gmu and build/sheng-gpu-smmu headers (prepare-houji-*.py)
and the board package's ShengGmuVotes.c (installed as kits/sheng).
"""
import hashlib, json, subprocess, sys
from pathlib import Path
from kernel_target import TRIPLE
ROOT = Path(__file__).resolve().parents[1]
for required in ('build/sheng-gmu/ShengGmuSource.h', 'build/sheng-gmu/ShengGmuVotesSource.h', 'build/sheng-gmu/ShengGmuCommandDbSource.h',
                 'build/sheng-gpu-smmu/ShengGpuSmmuSource.h', 'kits/sheng/ShengGmuVotes.c', 'kits/Sm8550Platform/ShengGmu.c'):
    if not (ROOT / required).is_file():
        sys.exit('missing input %s (run prepare-houji-gmu.py, prepare-houji-gpu-smmu.py, prepare-houji-gmu-votes.py; '
                 'the board package provides kits/sheng/ShengGmuVotes.c)' % required)
c_recipe = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/bsd_init.o.json').read_text().strip().rstrip(','))
cxx_recipe = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
out = ROOT / 'build/adreno740'
out.mkdir(parents=True, exist_ok=True)
sources = [ROOT / 'kits/Sm8550Platform' / name for name in ('ShengGmu.c', 'ShengGmuCommandDb.c')]
sources += [ROOT / 'kits/sheng/ShengGmuVotes.c']
sources += [ROOT / 'kits/AdrenoFirmware' / name for name in
            ('AdrenoHfi.c', 'AdrenoHfiStartup.c', 'AdrenoHfiVotes.c', 'AdrenoFirmware.c')]
# The SMMU context/stream/live-table kit and the PM4 packet encoder the driver calls into.
sources += sorted(p for p in (ROOT / 'kits/ArmSmmu4K').glob('ArmSmmu4K*.c'))
sources += [ROOT / 'kits/AdrenoPM4/AdrenoPM4.c']
objects = []
trace_hash = hashlib.sha256()
for path in sorted((ROOT / "drivers/Adreno740").glob("Native*")):
    if path.is_file():
        trace_hash.update(path.name.encode()); trace_hash.update(path.read_bytes())
trace_id = trace_hash.hexdigest()[:16]
(out / 'gpu-trace-build.json').write_text(json.dumps({
    'source_sha256': trace_hash.hexdigest(), 'trace_source_id': trace_id, 'target': TRIPLE,
}, indent=2)+'\n')
sources += sorted(p for p in (ROOT / 'drivers/Adreno740').glob('NativeAdreno*.cpp')
                  if p.name not in ('NativeAdrenoClient.cpp', 'NativeAdrenoService.cpp', 'NativeAdrenoAccelerator.cpp'))
# NativeAdrenoAccelerator.cpp is built staged by build-adreno740-accelerator.py (its initializer must not run at boot).
# NativeAdrenoService.cpp is the archive's NativeAdreno.o from build-arm-driver.py; start from that object only.
for source in sources:
    recipe = c_recipe if source.suffix == '.c' else cxx_recipe
    obj = out / (source.stem + ('.kit.o' if source.suffix == '.c' else '.o'))
    command, i = [], 0
    while i < len(recipe['arguments']):
        value = recipe['arguments'][i]
        if value == recipe['file']:
            command.append(str(source))
        elif value == '-o':
            command += ['-o', str(obj)]
            i += 1
        elif value in ('-MF', '-MJ'):
            i += 1
        elif value == '-Xclang' and recipe['arguments'][i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W') and value not in ('-MD', '-MP'):
            command.append(value)
        i += 1
    command += ['-I', str(ROOT / 'kits/sheng'), '-I', str(ROOT / 'kits/Sm8550Platform'), '-I', str(ROOT / 'kits/AdrenoFirmware'),
                '-I', str(ROOT / 'build/sheng-gmu'), '-I', str(ROOT / 'build/sheng-gpu-smmu'), '-I', str(ROOT / 'kits/AdrenoPM4'), '-I', str(ROOT / 'kits/ArmSmmu4K'), '-I', str(ROOT / '.cache/xnu-work/osfmk'),
                '-DNATIVE_GPU_BUILD_ID=0x' + trace_id + 'ULL', '-I', str(ROOT / 'drivers/Adreno740'), '-I', str(ROOT / 'build/adreno740/include'), '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-parameter', '-Wno-incompatible-sysroot', '-Wno-c99-designator',
                '-Wno-reorder-init-list', '-Wno-deprecated-enum-enum-conversion',
                '-Wno-unnecessary-virtual-specifier']
    result = subprocess.run(command, cwd=recipe['directory'], capture_output=True, text=True)
    if result.returncode:
        sys.exit(str(source) + ':\n' + result.stderr[-2500:])
    objects.append(obj)
# GMU, SQE and ZAP firmware as strong definitions over NativeAdrenoFirmwareDefaults.cpp's weak empty ones. The bytes come from the
# ignored local cache and must match the pins in scripts/data/adreno-inputs-houji.json; nothing here enters Git.
spec = json.loads((ROOT / 'scripts/data/adreno-inputs-houji.json').read_text())['firmware']
pins = spec['files']
local = ROOT / spec['cache']
embedded = [('_native_adreno_firmware_image', 'qcom/gmu_gen70900.bin'),
            ('_native_adreno_sqe_firmware_image', 'qcom/gen70900_sqe.fw'),
            ('_native_adreno_zap_image', 'qcom/sm8650/houji/gen70900_zap.mbn')]
# Firmware is pointer-free read-only data; use the existing __TEXT constant pool.
# Keep __DATA_CONST for relocatable constants: the 24A446 retained kexts leave
# only 0x123578 bytes there, shared with the aligned __LASTDATA_CONST page.
assembly = ['.section __TEXT,__const']
for label, key in embedded:
    if pins[key].get('embedded_symbol') != label:
        sys.exit('pin table assigns %s to another symbol' % key)
    path = local / key
    blob = path.read_bytes() if path.is_file() else b''
    if len(blob) != pins[key]['bytes'] or hashlib.sha256(blob).hexdigest() != pins[key]['sha256']:
        sys.exit('firmware %s is missing or does not match its pin (run stage-houji-gpu-firmware.py)' % key)
    assembly += ['.p2align 12', '.globl ' + label, label + ':', '.incbin ' + json.dumps(str(path)), label + '_end:',
                 '.p2align 3', '.globl ' + label + '_size', label + '_size:', '.quad ' + label + '_end-' + label]
# The SQE region is GpuSqeBytes (NativeAdrenoGpuContext.h); gen70900_sqe.fw without its first dword needs more than A740's 0x13000
# (patches/components/Adreno740/0001-gen70900-sqe-size.patch raises it to 0x16000).
context = (ROOT / 'drivers/Adreno740/NativeAdrenoGpuContext.h').read_text()
sqe_bytes = pins['qcom/gen70900_sqe.fw']['bytes'] - 4
if 'GpuSqeBytes=0x16000' not in context:
    sys.exit('drivers/Adreno740 lacks the gen70900 SQE window (GpuSqeBytes=0x16000); run scripts/apply-houji-component-patches.sh')
if sqe_bytes > 0x16000:
    sys.exit('gen70900_sqe.fw does not fit the 0x16000 SQE window')
(out / 'firmware.S').write_text('\n'.join(assembly) + '\n')
subprocess.run(['xcrun', 'clang', '-target', TRIPLE, '-Wno-incompatible-sysroot', '-c', out / 'firmware.S',
                '-o', out / 'firmware.o'], check=True)
objects.append(out / 'firmware.o')
archive = out / 'libAdreno740.a'
subprocess.run(['xcrun', 'ar', 'rcs', archive, *objects], check=True)
defined = subprocess.run(['xcrun', 'nm', '-g', archive], capture_output=True, text=True).stdout
missing = [s for s in ('_ShengGmuColdStart', '_ShengGmuBuildStartup',
                       '_ShengGmuCommandDbInputs', '_AdrenoFirmwarePlanGmu',
                       '_ArmSmmu4KAttachStreams', '_ArmSmmu4KBindMmio', '_AdrenoPM4Type7',
                       '_NativeAdrenoGmuContextBringup')
           if (' T ' + s) not in defined and (' S ' + s) not in defined]
if missing:
    sys.exit('Required kit definitions absent: ' + ', '.join(missing))
print('PASS: %d kit objects archived with all eight required definitions present; gen70900 GMU/SQE/ZAP embedded'
      % len(objects))
