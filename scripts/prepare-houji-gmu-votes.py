#!/usr/bin/env python3
"""Derive houji's GPU/GMU performance levels and BCM policy (build/sheng-gmu/ShengGmuVotesSource.h, ShengGmuCommandDbSource.h).

sheng's prepare-sheng-gmu-votes.py reads mainline OPP tables. houji.dts has the downstream qcom,gpu-pwrlevel-bins instead;
prepare-houji-gpu-inputs.py turns the selected bin (bin 0 unless HOUJI_GPU_PWRLEVELS says otherwise) into the same OPP rows:
  hz   = qcom,gpu-freq            level = qcom,level (RPMh ARC level)
  kbps = qcom,bus-table-ddr[qcom,bus-freq] (downstream kBps, the values mainline sm8650 puts in opp-peak-kBps)
  acd  = qcom,acd-level
and the GMU rows from qcom,gmu-freq-table (260 MHz LOW_SVS, 625 MHz SVS). The BCM policy is the pinned catalog's A750 record
(SH0 16, MC0 4, ACV fixed perfmode BIT(2) bw 10687500). The command-db reservation is aop_cmd_db_region@81c60000; its contents remain a
runtime input. Output names and macros are sheng's, which the board's ShengGmuVotes.c and the Adreno740 driver include.
"""
import hashlib,json,re,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CHIP=0x43051401
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def prepare():
 subprocess.run([sys.executable,ROOT/'scripts/prepare-houji-gpu-inputs.py'],check=True,timeout=60)
 pins=json.loads((ROOT/'scripts/data/adreno-inputs.json').read_text())
 platform_path=ROOT/'build/adreno-firmware/houji-platform.json';platform=json.loads(platform_path.read_text())
 records={}
 for kind,max_count in [('gpu',16),('gmu',4)]:
  entries=[]
  for e in platform['opps'][kind]:
   hz,level=e['hz'],e['level']
   if not hz or hz%1000 or hz//1000>0xffffffff:raise SystemExit('Unrepresentable OPP frequency')
   if not 0<level<=65535:raise SystemExit('Unrepresentable ARC level')
   entry=dict(hz=hz,level=level,kbps=e['kbps'] if kind=='gpu' else 0,acd_present=bool(e.get('acd_present')),acd=e.get('acd',0))
   if kind=='gpu' and not entry['kbps']:raise SystemExit('Missing active bandwidth')
   entries.append(entry)
  entries.sort(key=lambda e:e['hz'])
  if not entries or len(entries)+1>max_count or len({e['hz'] for e in entries})!=len(entries):raise SystemExit('Invalid OPP count/order')
  if any(entries[i]['level']<entries[i-1]['level'] for i in range(1,len(entries))):raise SystemExit('Nonmonotonic OPP levels')
  records[kind]=[dict(hz=0,level=0,kbps=0,acd_present=False,acd=0)]+entries
 if records['gpu'][1]['hz']!=231000000:raise SystemExit('Lowest GPU level is not 231 MHz')
 path='drivers/gpu/drm/msm/adreno/a6xx_catalog.c';catalog=ROOT/'.cache/adreno-source'/path
 if sha(catalog)!=pins['linux']['files'][path]['sha256']:raise SystemExit('Pinned catalog mismatch')
 record=re.search(r'\.chip_ids = ADRENO_CHIP_IDS\(0x43051401\)([\s\S]*?)\.preempt_record_size',catalog.read_text())[1]
 entries=re.findall(r'\{\s*\.name = "([A-Z0-9]+)",([^{}]+)\}',record)
 if [e[0] for e in entries]!=['SH0','MC0','ACV']:raise SystemExit('BCM order mismatch')
 policies=[]
 for name,body in entries:
  if name!='ACV':
   m=re.fullmatch(r'\s*\.buswidth = (\d+)\s*',body)
   if not m:raise SystemExit('Unrecognized proportional BCM policy')
   policies.append(dict(name=name,buswidth=int(m[1]),fixed=0,perfmode=0,perfmode_kbps=0))
  else:
   m=re.fullmatch(r'\s*\.fixed = true,\s*\.perfmode = BIT\((\d+)\),\s*\.perfmode_bw = (\d+),\s*',body)
   if not m or int(m[1])>=14:raise SystemExit('Unrecognized fixed BCM policy')
   policies.append(dict(name=name,buswidth=0,fixed=1,perfmode=1<<int(m[1]),perfmode_kbps=int(m[2])))
 if policies[2]['perfmode']!=4 or policies[2]['perfmode_kbps']!=10687500:raise SystemExit('A750 ACV policy differs')
 bandwidths=sorted({e['kbps'] for e in records['gpu']})
 out=ROOT/'build/sheng-gmu';out.mkdir(parents=True,exist_ok=True)
 text='/* Generated from houji.dts pwrlevel bin %d and the pinned A750 catalog; contains no command-db values. */\n#include <stdint.h>\n'%platform['selected_pwrlevels']
 text+='#define SHENG_GMU_VOTES_CHIP_ID '+hex(CHIP)+'u\n'
 text+='typedef struct {uint64_t hz;uint32_t level,kbps,acd_present,acd;} ShengGmuOpp;\n'
 for kind in ['gpu','gmu']:
  text+='#define SHENG_'+kind.upper()+'_OPPS '+str(len(records[kind]))+'u\n'
  text+='static const ShengGmuOpp sheng_'+kind+'_opps[]={\n'
  text+='\n'.join('{'+','.join(str(int(e[k])) for k in ['hz','level','kbps','acd_present','acd'])+'},' for e in records[kind])+'\n};\n'
 text+='#define SHENG_GPU_BANDWIDTHS '+str(len(bandwidths))+'u\nstatic const uint32_t sheng_gpu_bandwidths[]={'+','.join(map(str,bandwidths))+'};\n'
 text+='static const AdrenoHfiBcm sheng_bcm_policy[3]={\n'
 text+='\n'.join('{.buswidth='+str(e['buswidth'])+',.fixed='+str(e['fixed'])+',.perfmode='+str(e['perfmode'])+',.perfmode_kbps='+str(e['perfmode_kbps'])+'},' for e in policies)+'\n};\n'
 header=out/'ShengGmuVotesSource.h';header.write_text(text)
 db=platform['command_db']
 if not db.get('no_map') or db['base']!=0x81c60000:raise SystemExit('Command DB resource binding mismatch')
 db_base,db_bytes=db['base'],db['bytes']
 if db_bytes<144 or db_bytes>1048576:raise SystemExit('Unsupported command DB reservation size')
 db_header=out/'ShengGmuCommandDbSource.h'
 db_header.write_text('/* Pinned DT reservation (houji.dts aop_cmd_db_region), not observed hardware memory. */\n#define SHENG_GMU_COMMAND_DB_BASE UINT64_C('+hex(db_base)+')\n#define SHENG_GMU_COMMAND_DB_BYTES '+str(db_bytes)+'u\n')
 report=dict(board='houji',linux_revision=pins['linux']['commit'],dts_sha256=platform['dts_sha256'],platform_report_sha256=sha(platform_path),
  catalog_sha256=sha(catalog),pwrlevel_bin=platform['selected_pwrlevels'],pwrlevel_selected_by=platform['selected_by'],
  command_db_base=db_base,command_db_bytes=db_bytes,command_db_header_sha256=sha(db_header),opps=records,bandwidths_kbps=bandwidths,bcms=policies,
  generated_header_sha256=sha(header),actual_command_db_available=False,speed_bin_observed=False,hardware_ready=False)
 (out/'votes-source-report.json').write_text(json.dumps(report,indent=2)+'\n')
 print('PASS: houji bin %d: %d GPU levels %d..%d MHz, %d GMU levels, %d bandwidths, A750 BCM policy (ACV BIT(2)/10687500); command-db %#x/%#x stays a runtime input'
  %(platform['selected_pwrlevels'],len(records['gpu'])-1,records['gpu'][1]['hz']//1000000,records['gpu'][-1]['hz']//1000000,len(records['gmu'])-1,len(bandwidths),db_base,db_bytes))
 return out,report
if __name__=='__main__':prepare()
