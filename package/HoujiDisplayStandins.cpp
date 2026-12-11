// SPDX-License-Identifier: BSD-2-Clause-Patent
// houji: no Adreno driver is linked, so the GopFramebuffer component's weak GPU fence/trace
// hooks have no definitions and the static kernel link rejects them (the xnu kernel link has
// no weak-import precedent; asteroids T62/T64 hit the same and defined board stand-ins). These
// no-op stand-ins keep the component's CPU copy path (our only present path: no dpu-scanout,
// no fb-gpu) equal to the weak-null behavior on GPU boards: gpu trace stays disabled, the
// fences answer unknown, and gpuWrote() itself is unreachable without dpu-scanout=2
// (NativeLegacyDisplay startDirect exits before directOn is ever set).
#include <stdint.h>

extern "C" {

// NativeGpuTrace.h (NATIVE_GPU_TRACE_OPTIONAL): enabled()=false keeps every trace event out,
// exactly like an unlinked trace ring; record() is then never called (the event macro checks
// the pointer first) and is a no-op regardless.
// r101 (GPU board port): these four stand-ins are weak definitions now. Once Adreno740 is linked, its strong definitions
// (NativeGpuTrace.inc native_gpu_trace_enabled/_record, NativeAdrenoPublish.cpp native_adreno_fences/_detail) replace them
// instead of colliding as duplicate symbols; without the driver they still satisfy the static link exactly as before
// (peridot LegacyDisplaySupport27.cpp:50 uses the same weak native_adreno_fences fallback).
__attribute__((weak)) bool native_gpu_trace_enabled(void) { return false; }
__attribute__((weak)) void native_gpu_trace_record(uint32_t, uint32_t, const uint64_t *, uint32_t) {}

// NativeLegacyDisplay.cpp gpuWrote(): unreachable in this configuration (no dpu-scanout);
// "unknown" answers keep the fence state machine's documented CPU-only fallback available if
// a later round ever enables direct scanout.
__attribute__((weak)) bool native_adreno_fences(uint32_t *, uint32_t *) { return false; }
__attribute__((weak)) bool native_adreno_fences_detail(uint32_t *, uint32_t *, uint32_t *) { return false; }

// r68 (input round): NativeHidInput (unchanged fuxi/sheng copy) declares the touch digitizer feed of the board touch probe
// (sheng/aston TouchProbe.cpp) as weak_import; the static kernel link rejects undefined weak symbols (CI 45563568674 second
// link: _native_touch_count/_hid_reports/_ids/_seq/_set_sink/_xs/_ys). The 7 no-op touch stand-ins that lived here from
// 9d906f8 were replaced in r71 (2026-11-26) by the real producer: package/TouchProbe.cpp (the houji S3910 GPIO-SPI worker,
// firmware power-on device-verified in r70) now defines native_touch_set_sink and the native_touch_* seqlock globals.
// Keeping these definitions would be a duplicate-symbol link error (the P14 note warned exactly this).
// The GPU stand-ins stay (weak since r101), so a build without Adreno still links.

}
