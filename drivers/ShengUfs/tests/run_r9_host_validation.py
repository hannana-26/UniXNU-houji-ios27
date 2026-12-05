#!/usr/bin/env python3
"""Independent r9 host tests; refuses existing output, never edits production."""
import argparse, hashlib, json, os, platform, shutil, subprocess, sys, traceback
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--output',required=True,type=Path);p.add_argument('--compiler',default='clang++');a=p.parse_args()
out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
def atomic_json(name, value):
    temporary=out/(name+'.tmp')
    temporary.write_text(json.dumps(value,indent=2),encoding='utf-8')
    temporary.replace(out/name)
def failed_run(kind, value, tb):
    atomic_json('run-state.json',{'state':'failed','error':str(value)})
    (out/'exception.log').write_text(''.join(traceback.format_exception(kind,value,tb)),encoding='utf-8')
    sys.__excepthook__(kind,value,tb)
sys.excepthook=failed_run
atomic_json('run-state.json',{'state':'running'})
requested_compiler=a.compiler
a.compiler=shutil.which(a.compiler)
if not a.compiler:
    raise FileNotFoundError('compiler not found: '+requested_compiler)
# Preserve argv[0]: resolving clang++ to clang changes its link-driver mode.
a.compiler=os.path.abspath(a.compiler)
compiler_binary=str(Path(a.compiler).resolve())
tests=Path(__file__).resolve().parent;src=tests.parent;root=src.parents[1]
commands=[]
def run(cmd,name):
    cmd=list(map(str,cmd));commands.append(cmd)
    atomic_json('commands.json',commands)
    with (out/name).open('w') as f:
        f.write('$ '+ ' '.join(cmd)+'\n');f.flush()
        try: rc=subprocess.run(cmd,stdout=f,stderr=subprocess.STDOUT,timeout=45).returncode
        except subprocess.TimeoutExpired: rc=124;f.write('\nTIMEOUT after 45 seconds\n')
        f.write('\nEXIT '+str(rc)+'\n')
    return rc
run(['uname','-a'],'host.log');run([a.compiler,'--version'],'compiler.log')
(out/'environment.json').write_text(json.dumps({'platform':platform.platform(),'python':sys.version,'cwd':os.getcwd(),'compiler':a.compiler,'compiler_binary':compiler_binary,'compiler_sha256':hashlib.sha256(Path(compiler_binary).read_bytes()).hexdigest()},indent=2))
files=[src/n for n in ['FreezeEntry.h','FreezeOwnership.h','NativeUfs.cpp','RootCommands.h','freeze_adapter.cpp','freeze_adapter.h','platform_atomic.cpp','platform_atomic.h','RootTransportLayout.h','TransferPoll.h','RootDiagnostics.h']]+[Path(__file__),tests/'R9HostValidation.cpp']
(out/'source-hashes.json').write_text(json.dumps({str(f):hashlib.sha256(f.read_bytes()).hexdigest() for f in files},indent=2))
lines=(src/'NativeUfs.cpp').read_text().splitlines(keepends=True)
def section(start,end):
    return '#line '+str(start)+' "'+str(src/'NativeUfs.cpp')+'"\n'+''.join(lines[start-1:end])
# Fixed ranges deliberately fail closed on source drift, even under python -O.
checks=[(61,'enum FreezePublication'),(98,'}'),(1690,'static bool freezePanicCallValid'),
        (1699,'}'),(1745,'static IOLock'),(1790,'}'),
        (1831,'extern "C" int native_ufs_freeze_close'),(1834,'}'),
        (1867,'extern "C" void native_ufs_freeze_panic_abort'),(1889,'}')]
for index,prefix in checks:
    if index>=len(lines) or not lines[index].strip().startswith(prefix):
        raise RuntimeError('NativeUfs extraction boundary changed at line '+str(index+1))
(out/'R9NativePrefix.inc').write_text(section(62,99))
(out/'R9NativeSuffix.inc').write_text(section(1691,1700)+section(1746,1791)+section(1868,1890)+section(1832,1835))
shim=out/'os';shim.mkdir()
(shim/'atomic_private.h').write_text('''#pragma once
// HOST ONLY: adapt the XNU atomic API syntax to GCC/Clang intrinsics, not target ABI.
#define OS_ATOMIC_USES_CXX 0
#define OS_ATOMIC_CONFIG_SMP 1
#define os_atomic_init(p,v) __atomic_store_n(p,v,__ATOMIC_SEQ_CST)
#define os_atomic_load(p,o) __atomic_load_n(p,__ATOMIC_SEQ_CST)
#define os_atomic_store(p,v,o) __atomic_store_n(p,v,__ATOMIC_SEQ_CST)
#define os_cast_to_atomic_pointer(p) (p)
#define os_atomic_std(x) r9_##x
#define r9_memory_order_seq_cst __ATOMIC_SEQ_CST
#define r9_atomic_compare_exchange_strong_explicit(p,e,v,s,f) __atomic_compare_exchange_n(p,e,v,false,s,f)
''')
generated=[out/'R9NativePrefix.inc',out/'R9NativeSuffix.inc',shim/'atomic_private.h']
atomic_json('generated-hashes.json',{str(f):hashlib.sha256(f.read_bytes()).hexdigest() for f in generated})
cmd=[a.compiler,'-MMD','-MF',str(out/'dependencies.d'),'-std=c++17','-pthread','-Wall','-Wextra','-Wno-unused-function','-Wno-unused-variable','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(out),str(tests/'R9HostValidation.cpp'),'-o',str(out/'r9-host')]
rc=run(cmd,'compile.log')
results={}
if rc==0:
    atomic_json('executable-hash.json',{'sha256':hashlib.sha256((out/'r9-host').read_bytes()).hexdigest()})
    cases=[['stale-cas'],['close-active'],['overflow'],['activation'],['activation-fail'],['context-ensure'],['panic-irq-owner'],['race'],['owner-capacity'],['owner-exit-fail'],['owner-release-fail'],['owner-context'],['owner-enter-fail'],['cold-boundary']]
    cases += [['owner-nonok',str(i)] for i in range(1,12)]
    modes=['legacy','irq','panic','cold-owner','cold-range','cold-other','cold-ok','lock-fail','post-poison','post-irq','post-panic','ready-panic','ready-irq','ready-closed','tracked','tracked-validate','tracked-retain']
    cases += [[m,s] for m in modes+['entry-stale','entry-active','cold-post-range'] for s in ['write','sync']]
    cases += [['entry-nonok',s,str(i)] for i in range(1,12) for s in ['write','sync']]
    for case in cases:
        name='-'.join(case);results[name]=run([out/'r9-host']+case,name+'.log')
changed=[str(f) for f in files if hashlib.sha256(f.read_bytes()).hexdigest()!=json.loads((out/'source-hashes.json').read_text())[str(f)]]
atomic_json('commands.json',commands)
atomic_json('results.json',{'compile':rc,'cases':results,'source_changed':changed})
atomic_json('run-state.json',{'state':'failed' if rc or any(results.values()) or changed else 'complete','source_changed':changed})
print(json.dumps({'output':str(out),'compile':rc,'cases':len(results),'failed':{k:v for k,v in results.items() if v}},indent=2))
sys.exit(1 if rc or any(results.values()) or changed else 0)
