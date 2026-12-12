// houji (SM8650): copied from UniXNU-sheng c8f92b2 package/GpuMemoryPool.cpp; file name, symbols, the IOLog text and the gpu-pool
// boot argument kept. houji changes: kStockReserved rebuilt from houji.dts reserved-memory (incl. trust_ui_vm 0xf3800000), and the
// probe only runs when gpu-pool is given explicitly and non-zero (sheng: on unless gpu-pool=0), because the table comes from a draft DTS.
// The GPU's memory pool outside the kernel's window. DarwinBoot lists the largest runs of free memory that lie outside the window in
// /chosen/darwinboot-memory-outside ((base, size) pairs of 64-bit values, unused pairs zero): on sheng the free part of the low DRAM
// bank, which is too far from the window for the kernel's page array. Each run is handed to the GPU driver, which serves buffer
// objects from it before it takes pageable memory of the window (Adreno740 NativeAdrenoPool). The tree has the table only for an
// OS profile that asks for it (payload.adt owned_memory_outside_ranges); `gpu-pool=0` makes the driver ignore the runs.
#include <IOKit/IOLib.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <string.h>
#include <pexpert/pexpert.h>

extern "C" IOReturn native_adreno_pool_add(uint64_t physical, uint64_t bytes) __attribute__((weak));   // Adreno740 NativeAdrenoPool.cpp
// For the boot log: [0] runs in the table, [1] runs the driver took, [2] KiB the driver took, [3] the last refusal.
extern "C" {volatile uint32_t native_gpu_pool_board[4];}

// Memory the stock firmware keeps from the HLOS. sheng's table (mpss 0x8a800000, tz 0xd8000000-0xe3940000, ...) is SM8550 Kalama
// layout and does not apply. houji: rebuilt from houji.dts /reserved-memory (lines 50-451), every region with a fixed reg below
// 4 GiB, merged where only small gaps lie between them, plus two runs without a reg in the tree. A CPU store into such memory is
// a synchronous external abort (sheng run73: the pool's zero fill panicked with "Unhandled implementation specific error"), so
// these parts of the runs never reach the driver. houji.dts is still marked DRAFT (copied from shennong, same SM8650) in its own
// header: the table must be checked against this unit's DTB before gpu-pool is turned on.
static const struct {uint64_t base, end;} kStockReserved[] = {
    {0x80000000ull, 0x81200000ull},   // gunyah_hyp 0x80000000+0xe00000, cpusys_vm 0x80e00000+0x400000 (houji.dts:83-93)
    {0x816e0000ull, 0x81f20000ull},   // dump_display .. xbl_dtlog, xbl_md, aop image, aop_cmd_db, aop/tme/uefi, chipinfo, smem, adsp_mhi (:95-150)
    {0x824a0000ull, 0x84c00000ull},   // pvmfw, global_sync, tz_stat, qdss (reusable), qlink_logging, xbl_ramdump (:152-193)
    {0x86b00000ull, 0xa2580000ull},   // mpss_dsm, mpss_dsm_2, mpss, q6_mpss_dtb, ipa, gpu_microcode 0x9b09a000, lost_reg, spss, spu,
                                      // camera, video, cvp, cdsp, q6 dtbs, adspslpi up to 0x9df00000+0x4680000 (:183-330), contiguous
    {0xa7000000ull, 0xa7400000ull},   // ramoops (:434-441)
    {0xd8000000ull, 0xd8800000ull},   // tz_merged (:332-336); sheng's stock TZ run reached 0xe3940000, houji's extent is unverified
    {0xf3800000ull, 0xf7c00000ull},   // trust_ui_vm 0xf3800000+0x4400000, "reusable" (:353-359): DarwinBoot may report it free
    {0xf7c00000ull, 0xfc400000ull},   // oem_vm_region@f7c00000 (:361-365): no reg in the tree; assumed to reach splash_region
    {0xfc400000ull, 0xfef00000ull},   // splash_region 0xfc400000+0x2b00000 (:68-72): the GOP framebuffer the CPU present writes
    {0xfef00000ull, 0xffe00000ull},   // hwfence-shmem 0xff100000+0x2dd000 (:338-342), llcc_lpi 0xff800000+0x600000 (:367-371) and the
                                      // gaps around them (sheng run73 faulted in the gap after its hardware fence buffer)
};
// KiB of the runs left out as stock reserved memory, for the boot log.
extern "C" {volatile uint32_t native_gpu_pool_reserved_kib;}

static void addRun(uint64_t base, uint64_t end, IOReturn *last)
{
    for (const auto &r : kStockReserved) {
        if (end <= r.base || base >= r.end) continue;
        native_gpu_pool_reserved_kib = native_gpu_pool_reserved_kib + (uint32_t)(((end < r.end ? end : r.end) - (base > r.base ? base : r.base)) >> 10);
        if (base < r.base) addRun(base, r.base, last);
        if (end > r.end) addRun(r.end, end, last);
        return;
    }
    if (end - base < (1ull << 20)) return;
    native_gpu_pool_board[0] = native_gpu_pool_board[0] + 1;
    const IOReturn status = native_adreno_pool_add(base, end - base);
    if (status == kIOReturnSuccess) {
        native_gpu_pool_board[1] = native_gpu_pool_board[1] + 1;
        native_gpu_pool_board[2] = native_gpu_pool_board[2] + (uint32_t)((end - base) >> 10);
    } else {
        native_gpu_pool_board[3] = (uint32_t)status;
        *last = status;
    }
    IOLog("sheng gpu pool: 0x%llx + 0x%llx: %x\n", (unsigned long long)base, (unsigned long long)(end - base), status);
}

// A kernel that adopts the memory outside its window as VM memory (window-outside-memory-adoption.patch) owns these runs: the
// driver gets none of them and takes its buffer objects from the VM as everything else does. The patch belongs to the macos-27.3
// xnu-12377.121.6 profile; this ios-27.0.1 kernel never defines the counter, and the kernel link refuses undefined weak imports
// (CI 48905082846), so the board file carries a neutral weak definition (0) and the guard below keeps sheng's adoption path off.
// r101 attempt-5 fix (CI 48910495135): the weak definition needs visibility("hidden") like the tree's other weak definitions —
// a default-visibility weak symbol is interposable, the linker emits chained-fixup binds for it and prelink rejects the kernel
// with 'Chained fixup imports are not supported'.
extern "C" {uint32_t ml_outside_memory_pages __attribute__((weak, visibility("hidden")));}

extern "C" void sheng_gpu_pool_probe(void)
{
    if (!native_adreno_pool_add) return;
    // houji: default off. The driver treats a missing gpu-pool as 1; this board probe hands it no runs unless gpu-pool=1 or 2 is set.
    {uint32_t pool = 0; if (!PE_parse_boot_argn("gpu-pool", &pool, sizeof pool) || !pool) return;}
    if (&ml_outside_memory_pages && ml_outside_memory_pages) return;
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!chosen) return;
    OSData *table = OSDynamicCast(OSData, chosen->getProperty("darwinboot-memory-outside"));
    if (table && table->getLength() >= 16) {
        const uint8_t *bytes = static_cast<const uint8_t *>(table->getBytesNoCopy());
        for (unsigned i = 0; i + 16 <= table->getLength(); i += 16) {
            uint64_t base = 0, size = 0;
            memcpy(&base, bytes + i, 8);
            memcpy(&size, bytes + i + 8, 8);
            if (!size) continue;
            IOReturn last = kIOReturnSuccess;
            addRun(base, base + size, &last);
        }
    }
    chosen->release();
}
