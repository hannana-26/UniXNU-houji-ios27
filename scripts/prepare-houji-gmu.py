#!/usr/bin/env python3
"""Generate houji's GMU register/setup header (build/sheng-gmu/ShengGmuSource.h) from exact pinned source; no device I/O.

sheng's prepare-sheng-gmu.py with houji inputs: the windows come from prepare-houji-gpu-inputs.py (downstream houji.dts in mainline
form, GMU core window at 0x3d6a000), the catalog record is the A750's (0x43051401, gmu_chipid 0x7090100) and the firmware pin is
gmu_gen70900.bin. The output path and macro names stay those of sheng, which Sm8550Platform/ShengGmu.c and the Adreno740 driver include.
The RSC/PDC sequence is a6xx_gmu_rpmh_init's adreno_is_a740_family() branch, which covers A750 (ADRENO_7XX_GEN3); the script checks
that in the pinned adreno_gpu.h instead of assuming it.
"""
import ast,hashlib,json,re,subprocess,sys,xml.etree.ElementTree as ET
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CHIP=0x43051401
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def prepare():
 pins=json.loads((ROOT/'scripts/data/adreno-inputs.json').read_text());cache=ROOT/'.cache/adreno-source'
 houji=json.loads((ROOT/'scripts/data/adreno-inputs-houji.json').read_text())
 sources=['drivers/gpu/drm/msm/adreno/'+s for s in ['a6xx_gmu.c','a6xx_gmu.h','a6xx_gpu.c','a6xx_gpu.h','a6xx_catalog.c','adreno_gpu.h']]
 sources+=['drivers/gpu/drm/msm/registers/adreno/'+s for s in ['a6xx.xml','a6xx_gmu.xml']]
 for name in sources:
  if sha(cache/name)!=pins['linux']['files'][name]['sha256']:raise SystemExit('Pinned source differs: '+name)
 subprocess.run([sys.executable,ROOT/'scripts/prepare-houji-gpu-inputs.py'],check=True,timeout=60)
 platform=json.loads((ROOT/'build/adreno-firmware/houji-platform.json').read_text())
 ordered=['gmu','rscc','gmu_pdc','kgsl_3d0_reg_memory','cx_mem']
 if platform['window_names']!=ordered:raise SystemExit('Platform window order differs')
 windows=[{k:platform['windows'][n][k] for k in ('base','bytes')} for n in ordered]
 if platform['gmu_window_convention']['core_gpu_delta']!=0x6a000:raise SystemExit('GMU window convention differs')
 gpu=(cache/'drivers/gpu/drm/msm/adreno/a6xx_gpu.c').read_text()
 if 'cx_misc_mmio = msm_ioremap(pdev, "cx_mem")' not in gpu:raise SystemExit('Actual CX binding differs')
 family=(cache/'drivers/gpu/drm/msm/adreno/adreno_gpu.h').read_text()
 m=re.search(r'static inline int adreno_is_a740_family\(struct adreno_gpu \*gpu\)\s*\{([\s\S]*?)\n\}',family)
 if not m or 'ADRENO_7XX_GEN3' not in m[1]:raise SystemExit('adreno_is_a740_family does not cover ADRENO_7XX_GEN3 (A750)')
 ns={'r':'http://nouveau.freedesktop.org/'}
 trees=[ET.parse(cache/('drivers/gpu/drm/msm/registers/adreno/'+s)).getroot() for s in ['a6xx.xml','a6xx_gmu.xml']]
 regs={}
 def register(symbol,domain,name,variant=None):
  matches=[]
  for tree in trees:
   for d in tree.findall('r:domain',ns):
    if d.attrib['name']==domain:
     matches += [n for n in d.findall('r:reg32',ns) if n.attrib.get('name')==name and (variant is None or n.attrib.get('variants')==variant)]
  if len(matches)!=1:raise SystemExit('Ambiguous/missing source register '+symbol)
  regs[symbol]=int(matches[0].attrib['offset'],0);return matches[0]
 core=['GMU_CM3_ITCM_START','GMU_CM3_DTCM_START','GMU_CM3_SYSRESET','GMU_CM3_BOOT_CONFIG',
  'GMU_CM3_FW_INIT_RESULT','GMU_CM3_CFG','GMU_HFI_QTBL_ADDR','GMU_HFI_QTBL_INFO','GMU_HFI_CTRL_INIT',
  'GMU_HFI_CTRL_STATUS','GMU_HOST2GMU_INTR_SET','GMU_SYS_BUS_CONFIG','GMU_ICACHE_CONFIG','GMU_DCACHE_CONFIG',
  'GMU_AHB_FENCE_RANGE_0','GMU_GMU2HOST_INTR_INFO','GMU_AO_HOST_INTERRUPT_STATUS']
 for name in core:register('REG_'+name,'A6XX',name)
 for name in ['GPU_GMU_CX_GMU_CX_FALNEXT_INTF','GPU_GMU_CX_GMU_CX_FAL_INTF']:register('REG_'+name,'A6XX',name,'A6XX')
 for i in [8,9,10]:register('REG_GMU_GENERAL_'+str(i),'A6XX','GMU_GENERAL_'+str(i),'A7XX')
 rsc=['GPU_RSCC_RSC_STATUS0_DRV0','RSCC_PDC_SLAVE_ID_DRV0','RSCC_HIDDEN_TCS_CMD0_ADDR','RSCC_HIDDEN_TCS_CMD0_DATA',
  'RSCC_OVERRIDE_START_ADDR','RSCC_PDC_SEQ_START_ADDR','RSCC_PDC_MATCH_VALUE_LO','RSCC_PDC_MATCH_VALUE_HI','RSCC_SEQ_BUSY_DRV0']
 for name in rsc:register('REG_'+name,'A6XX',name)
 register('REG_RSCC_SEQ_MEM_0_DRV0_A740','A6XX','RSCC_SEQ_MEM_0_DRV0_A740','A7XX')
 register('REG_CX_MISC_TCM_RET_CNTL','A6XX_CX_MISC','CX_MISC_TCM_RET_CNTL','A7XX-')
 register('REG_GBIF_QSB_SIDE0','A6XX','GBIF_QSB_SIDE0')
 for name in ['SEQ_START_ADDR','ENABLE_PDC']:register('REG_PDC_GPU_'+name,'A6XX_PDC','GPU_'+name)
 delta=windows[0]['base']-windows[3]['base']
 # Every GMU core register the kit touches must land inside the 0x3d6a000 window (ShengGmu.c core_offset = word*4 - delta).
 for name in core+['GPU_GMU_CX_GMU_CX_FALNEXT_INTF','GPU_GMU_CX_GMU_CX_FAL_INTF','GMU_GENERAL_8','GMU_GENERAL_9','GMU_GENERAL_10']:
  at=regs['REG_'+name]*4-delta
  if not 0<=at<=windows[0]['bytes']-4:raise SystemExit('GMU core register outside the window: '+name)
 def field(domain,name,bit):
  for tree in trees:
   for d in tree.findall('r:domain',ns):
    if d.attrib['name']!=domain:continue
    for reg in d.findall('r:reg32',ns):
     if reg.attrib.get('name')==name:
      for f in reg.findall('r:bitfield',ns):
       if f.attrib.get('name')==bit:return 1<<int(f.attrib['pos'])
  raise SystemExit('Missing actual fatal bit '+bit)
 fatal=sum(field('A6XX','GMU_AO_HOST_INTERRUPT_STATUS',b) for b in ['WDOG_BITE','FENCE_ERR','HOST_AHB_BUS_ERROR'])
 cm3=field('A6XX','GMU_GMU2HOST_INTR_INFO','CM3_FAULT')
 source=(cache/'drivers/gpu/drm/msm/adreno/a6xx_gmu.c').read_text()
 init=source[source.index('static void a6xx_gmu_rpmh_init('):source.index('/*\n * The lowest 16 bits')]
 def number(expression):
  expression=expression.strip()
  if '?' in expression:
   if not expression.startswith('adreno_is_a740_family(adreno_gpu)'):raise SystemExit('Unrecognized conditional')
   expression=expression.split('?',1)[1].split(':',1)[0].strip()
  expression=re.sub(r'BIT\((\d+)\)',lambda m:str(1<<int(m[1])),expression)
  expression=expression.replace('seqmem0_drv0_reg',str(regs['REG_RSCC_SEQ_MEM_0_DRV0_A740']))
  for name,value in regs.items():
   original=name.replace('REG_','REG_A6XX_',1)
   expression=re.sub(r'\b'+original+r'\b',str(value),expression)
  parsed=ast.parse(expression,mode='eval')
  if any(not isinstance(n,(ast.Expression,ast.Constant,ast.BinOp,ast.Add)) for n in ast.walk(parsed)):raise SystemExit('Unsupported source expression '+expression)
  return eval(compile(parsed,'<pinned-source-constant>','eval'),{'__builtins__':{}})
 setup=[]
 # A7xx: pdc_in_aop, so only the RSC writes and the two final PDC writes apply (the PDC sequencer uCode lives in AOP).
 if 'adreno_is_a7xx(adreno_gpu))\n\t\tpdc_in_aop = true;' not in init:raise SystemExit('A7xx PDC-in-AOP selection absent')
 prefix=init[init.index('/* Disable SDE clock gating */'):init.index('/* The second spin')]
 for reg,value in re.findall(r'gmu_write_rscc\(gmu,\s*([^,]+),\s*([\s\S]*?)\);',prefix):setup.append((1,4*number(reg),number(value)))
 if 'seqmem0_drv0_reg = REG_A7XX_RSCC_SEQ_MEM_0_DRV0_A740;' not in init:raise SystemExit('A740-family sequencer selection absent')
 sequence=init[init.index('gmu_write_rscc(gmu, seqmem0_drv0_reg,'):init.index('} else {',init.index('gmu_write_rscc(gmu, seqmem0_drv0_reg,'))]
 for reg,value in re.findall(r'gmu_write_rscc\(gmu,\s*([^,]+),\s*([^;]+)\);',sequence):setup.append((1,4*number(reg),number(value)))
 tail=init[init.index('setup_pdc:'):]
 for reg,value in re.findall(r'pdc_write\(pdcptr,\s*([^,]+),\s*([^;]+)\);',tail):setup.append((2,4*number(reg),number(value)))
 if len(setup)!=19:raise SystemExit('Actual A740-family RSC/PDC sequence length differs: '+str(len(setup)))
 for window,offset,value in setup:
  if offset&3 or offset+4>windows[window]['bytes'] or not 0<=value<=0xffffffff:raise SystemExit('Generated setup outside actual resource')
 catalog=(cache/'drivers/gpu/drm/msm/adreno/a6xx_catalog.c').read_text()
 record=re.search(r'\.chip_ids = ADRENO_CHIP_IDS\(0x43051401\)([\s\S]*?)\.preempt_record_size',catalog)
 if not record or not all(t in record[1] for t in ['ADRENO_7XX_GEN3','gen70900_sqe.fw','gmu_gen70900.bin','.gmem = 3 * SZ_1M','a7xx_gpu_funcs','gen70900_zap.mbn']):
  raise SystemExit('Pinned catalog lacks the matching A750 record')
 chip=int(re.search(r'\.gmu_chipid = (0x[0-9a-f]+)',record[1])[1],0)
 if chip!=0x7090100:raise SystemExit('A750 GMU firmware chip id differs: '+hex(chip))
 firmware=houji['firmware']['files']['qcom/gmu_gen70900.bin']
 out=ROOT/'build/sheng-gmu';out.mkdir(parents=True,exist_ok=True)
 defines='\n'.join('#define '+key+' UINT32_C('+hex(value)+')' for key,value in regs.items())
 text='/* Generated from pinned inputs for houji (A750). Do not commit. */\n#include <stdint.h>\n#include <stddef.h>\n'+defines+'\n'
 text+='#define SHENG_GMU_CHIP_ID UINT32_C('+hex(CHIP)+')\n#define SHENG_GMU_FW_CHIP_ID UINT32_C('+hex(chip)+')\n'
 text+='#define SHENG_GMU_CORE_GPU_DELTA '+hex(delta)+'u\n'
 text+='#define SHENG_GMU_FIRMWARE_BYTES '+str(firmware['bytes'])+'u\n'
 text+='#define SHENG_GMU_AO_FATAL_MASK '+hex(fatal)+'u\n#define SHENG_GMU_CM3_FATAL_MASK '+hex(cm3)+'u\n'
 text+='static const uint8_t sheng_gmu_firmware_sha256[32]={'+','.join('0x'+firmware['sha256'][i:i+2] for i in range(0,64,2))+'};\n'
 text+='static const uint64_t sheng_gmu_window_physical[5]={'+','.join(hex(w['base']) for w in windows)+'};\n'
 text+='static const size_t sheng_gmu_window_bytes[5]={'+','.join(hex(w['bytes']) for w in windows)+'};\n'
 text+='typedef struct {unsigned window;size_t byte_offset;uint32_t value;} ShengGmuSetupWrite;\n'
 text+='#define SHENG_GMU_RSC_SETUP_COUNT 19u\nstatic const ShengGmuSetupWrite sheng_gmu_rsc_setup[19]={\n'
 text+='\n'.join('{'+str(window)+','+hex(offset)+','+hex(value)+'},' for window,offset,value in setup)+'\n};\n'
 header=out/'ShengGmuSource.h';header.write_text(text)
 report=dict(board='houji',linux_revision=pins['linux']['commit'],source_sha256={n:sha(cache/n) for n in sources},
  platform_report_sha256=sha(ROOT/'build/adreno-firmware/houji-platform.json'),dts_sha256=platform['dts_sha256'],
  chip_id=CHIP,registers=regs,window_names=ordered,windows=windows,core_gpu_delta=delta,rsc_setup=setup,
  gmu_firmware_chip_id=chip,firmware_policy=firmware,generated_header_sha256=sha(header),source_analysis_only=True,hardware_registers_observed=False)
 (out/'source-report.json').write_text(json.dumps(report,indent=2)+'\n')
 print('PASS: houji A750 GMU header: chip %#x, GMU fw chip %#x, %d-byte gmu_gen70900.bin pin, windows %s, delta %#x, 19-write RSC/PDC sequence; source evidence only'
  %(CHIP,chip,firmware['bytes'],' '.join('%#x/%#x'%(w['base'],w['bytes']) for w in windows),delta))
 return out,report
if __name__=='__main__':prepare()
