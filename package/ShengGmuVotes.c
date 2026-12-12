/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* houji (SM8650, Adreno 750 chip 0x43051401): copied from UniXNU-sheng c8f92b2 package/ShengGmuVotes.c; file name and symbols
 * kept. houji changes:
 *   - the build refuses a generated ShengGmuVotesSource.h whose SHENG_GMU_VOTES_CHIP_ID is not the A750 chip (sheng generates
 *     0x43050a01 from the A740 catalog entry; votes built for that chip must not reach this GPU). The run-time check against
 *     in->chip_id is sheng's.
 *   - the ACV BCM policy is the A750 one, a6xx_catalog.c:1609-1614 (chip 0x43051401): fixed, perfmode BIT(2), perfmode_bw
 *     10687500, where A740 has BIT(3) / 16500000 (:1530-1535). It is applied over the generated policy row, so a generator
 *     that still reads the A740 catalog entry cannot leave A740 ACV values in the HFI table. SH0 16 / MC0 4 are equal on both.
 * The OPP tables (sheng_gpu_opps / sheng_gmu_opps / bandwidths) still come from the generated header; for houji they must be
 * derived from houji.dts qcom,gpu-pwrlevel-bins and qcom,gmu-freq-table (scripts, not this file). */
#include "ShengGmuVotes.h"
#include "ShengGmuVotesSource.h"
/* r101 attempt-4 link fix (CI 48905082846): the Adreno archive's NativeAdrenoPublish.o weak-imports the kernel's
 * device-pager close report (gpupool-device-pager-close.patch, owned by the macos-27.3 xnu-12377.121.6 profile), and
 * the kernel link refuses undefined weak imports. This board file ships a neutral weak definition inside the same
 * archive, so the reference always resolves: the stub refuses every view, NativeAdrenoPublish keeps views untracked
 * (hook != null but the call fails), which is exactly the absent-patch behavior the weak-import guard encodes.
 * r101 attempt-5 fix (CI 48910495135): the definition must also be visibility("hidden") like every other weak
 * definition in this tree (BootDiagExport.c, BootUiTraceProbe.c, BootSpringBoardProfile.h): a default-visibility
 * weak symbol is interposable, the linker encodes its GOT entries as chained-fixup binds and prelink rejects the
 * native kernel with 'Chained fixup imports are not supported'. A hidden weak symbol cannot be overridden, so the
 * linker emits plain rebases and the fixups table keeps zero imports. */
#include <mach/kern_return.h>
__attribute__((weak, visibility("hidden"))) kern_return_t
iokit_physical_descriptor_close_notify(void *descriptor, void (*handler)(void *), void *context)
{ (void)descriptor; (void)handler; (void)context; return KERN_FAILURE; }
#define HOUJI_GMU_VOTES_CHIP_ID 0x43051401u
#define HOUJI_ACV_PERFMODE (1u << 2)
#define HOUJI_ACV_PERFMODE_KBPS 10687500u
_Static_assert(SHENG_GMU_VOTES_CHIP_ID == HOUJI_GMU_VOTES_CHIP_ID,
               "ShengGmuVotesSource.h was generated for another chip; houji needs the A750 (0x43051401) catalog entry");
AdrenoHfiStartupStatus ShengGmuBuildStartup(const ShengGmuVoteInputs *in,AdrenoHfiStartupConfig *out)
{
    if(!in || !out || in->chip_id!=SHENG_GMU_VOTES_CHIP_ID || in->gmxc_present>1 ||
        in->enable_acd>1 || in->enable_ifpc>1 ||
        (!in->gmxc_present && (in->gmxc.data || in->gmxc.bytes)))return AdrenoHfiStartupInvalid;
    AdrenoHfiStartupConfig c={0};uint32_t votes[16],levels[16];
    const ShengGmuAux *gpu_secondary=in->gmxc_present?&in->gmxc:&in->mx;
    for(unsigned i=0;i<SHENG_GPU_OPPS;++i)levels[i]=sheng_gpu_opps[i].level;
    if(AdrenoHfiArcVotes(levels,SHENG_GPU_OPPS,in->gfx.data,in->gfx.bytes,
        gpu_secondary->data,gpu_secondary->bytes,votes,16))return AdrenoHfiStartupInvalid;
    c.gpu_count=SHENG_GPU_OPPS;
    for(unsigned i=0;i<c.gpu_count;++i) {
        c.gpu[i]=(AdrenoHfiPerformanceLevel){sheng_gpu_opps[i].hz,votes[i]};
        if(in->enable_acd && sheng_gpu_opps[i].acd_present) {
            c.acd_enable_mask|=1u<<i;c.acd_data[c.acd_count++]=sheng_gpu_opps[i].acd;
        }
    }
    if(c.acd_count)c.acd_version=c.acd_stride=1;
    for(unsigned i=0;i<SHENG_GMU_OPPS;++i)levels[i]=sheng_gmu_opps[i].level;
    if(AdrenoHfiArcVotes(levels,SHENG_GMU_OPPS,in->cx.data,in->cx.bytes,
        in->mx.data,in->mx.bytes,votes,16))return AdrenoHfiStartupInvalid;
    c.gmu_count=SHENG_GMU_OPPS;
    for(unsigned i=0;i<c.gmu_count;++i)c.gmu[i]=(AdrenoHfiPerformanceLevel){sheng_gmu_opps[i].hz,votes[i]};
    const ShengGmuBcmInput *inputs[]={&in->sh0,&in->mc0,&in->acv};AdrenoHfiBcm bcms[3];
    for(unsigned i=0;i<3;++i) {
        bcms[i]=sheng_bcm_policy[i];bcms[i].address=inputs[i]->address;
        if(i==2) {   /* houji: A750 ACV (a6xx_catalog.c:1609-1614) */
            bcms[i].fixed=1;bcms[i].perfmode=HOUJI_ACV_PERFMODE;bcms[i].perfmode_kbps=HOUJI_ACV_PERFMODE_KBPS;
        }
        if(AdrenoHfiBcmAux(bcms+i,inputs[i]->aux.data,inputs[i]->aux.bytes))return AdrenoHfiStartupInvalid;
    }
    if(AdrenoHfiBuildBandwidth(sheng_gpu_bandwidths,SHENG_GPU_BANDWIDTHS,bcms,3,in->cn0_address,&c))
        return AdrenoHfiStartupInvalid;
    c.enable_ifpc=in->enable_ifpc;
    if(AdrenoHfiStartupValidate(&c))return AdrenoHfiStartupInvalid;
    *out=c;return AdrenoHfiStartupSuccess;
}
unsigned ShengGmuPerfVote(unsigned perf,unsigned *bandwidth)
{
    if(perf<1)perf=1;
    if(perf>=SHENG_GPU_OPPS)perf=SHENG_GPU_OPPS-1;
    unsigned bw=1;
    for(unsigned i=1;i<SHENG_GPU_BANDWIDTHS;++i)if(sheng_gpu_bandwidths[i]==sheng_gpu_opps[perf].kbps){bw=i;break;}
    if(bandwidth)*bandwidth=bw;
    return perf;
}
