# Founder-source review r1 — 2026-12-05

Source inspection only. No compiler/test execution, CI dispatch, device operation or driver edit. Target remains houji/SM8650 iOS 27.0.1 (24A446, arm64e), APFS + official IPSW + SHNGROOT, GPU A first. Keep freeze disabled.

## Confirmed and corrected

- The previous selected-script cache was not a complete driver review; missing matches did not prove absence.
- Inspected full shallow trees: rponeawa/UniXNU `0c1bac3d51a3009dca1708b15a5198f4b43d057a`; rponeawa/UniXNU-sheng `68800685763d755c368775b848dd703fb3f8a3ce`; pinned ShengUfs `57f031c99d7f69ffa611626bebaeab0731e93254`; fork-main RamBlock `737f6dae119ef11990e77dc06bcead945098865e`; SM8550 common `a9f45dc60c035084b95463781538380f4c3606c9`.
- RamBlock permanent stop really closes online admission, waits direct inflight and flushes; overlay flush really synchronizes data before bitmap and bitmap afterward. These are already present locally: NativeRamBlock.cpp SHA256 `772d47a069c50c9bf92f6c9292668340e005a61d996651033d9af2b6474b897c`; PersistOverlay.h `090b8e97cfc056619ab8621d8f4b5e7e20025753d29f958a42a4cdaf0b832b2d`. Do not reinvent them.
- New ShengUfs has actual production FIFO multi-slot/IRQ/zero-copy, strict completion and boot-time queue stopping. It does not thereby supply runtime all-producer shutdown, cancellation of queued waiters, or retained-buffer DMA retirement. Zero-copy error paths require additional lifetime scrutiny; a comment promising retained buffers is not an enforced ownership mechanism.
- GPU staged power reads/writes, busHalt-before-reset and SMMU fail-closed retention are real source mechanisms. They are SM8550/A740 patterns, not houji A750 validation. The standalone SMMU host script explicitly reports software_peer_only, kernel_integrated=false and hardware_ready=false; it was not run here.
- Actual sheng package workflow pins tool UniXNU `82b847c4ac3f68a57024b3082ffa3a03442defd9`, not the fork-main snapshot. That tree has RamBlock `4be2d7eb05ef5a98126c91e0302c149140c0e3e1` and Adreno740 `6fa7bae2a5b3b523e790eb3e0348af4d98969e4d`. Complete resolver/override closure and those implementation differences remain pending. UEFI checkout lacks explicit ref.
- Historical [green lab run](https://github.com/rponeawa/UniXNU-sheng/actions/runs/43708351542) succeeded only at exporting local inputs; images skipped. [Recent failed run](https://github.com/rponeawa/UniXNU-sheng/actions/runs/43732272432) failed record validation, not compiler. Neither proves a current target build result.

## Source evidence

- [RamBlock stop](https://github.com/UniXNU/RamBlock/blob/737f6dae119ef11990e77dc06bcead945098865e/NativeRamBlock.cpp#L590-L602) and [ordered overlay flush](https://github.com/UniXNU/RamBlock/blob/737f6dae119ef11990e77dc06bcead945098865e/PersistOverlay.h#L178-L198).
- [Workflow tool checkout](https://github.com/rponeawa/UniXNU-sheng/blob/68800685763d755c368775b848dd703fb3f8a3ce/.github/workflows/package.yml#L39-L53).
- [GPU restart](https://github.com/rponeawa/UniXNU-sheng/blob/68800685763d755c368775b848dd703fb3f8a3ce/package/GpuPowerProbe.cpp#L1643-L1686).
- [SMMU test evidence limits](https://github.com/rponeawa/UniXNU-sheng/blob/68800685763d755c368775b848dd703fb3f8a3ce/scripts/check-sheng-gpu-smmu.py#L63-L70).
- [Upstream retained-property pattern](https://github.com/rponeawa/UniXNU-sheng/blob/68800685763d755c368775b848dd703fb3f8a3ce/package/HidInputProbe.cpp#L82-L121).

Detailed local source-line matrix and limitations: [full report](<D:/yizhishouji/work/rponeawa-review-r1/REPORT.md>).

## Local outstanding defects

Diagnostic draft UUID still uses borrowed getProperty; media retain does not retain that property. copyProperty protects object lifetime, not atomic UUID/topology consistency. copyParentEntry protects each hop but only first parent and per-hop topology; actual OSPtr macro mode remains unverified. selectVolumeSeed remains an independent borrowed-property/provider and side-effect issue. No original human host-compiler authorization was recovered.

W8 dirty callback still unconditional OK; hostRead ungated; no actual orchestrator; software inflight is not DMA quiet. W9 authorization consumer absent. Token early-return leaks remain design-only; GF_CONTEXT needs durable deferred ownership, not unconditional release. No draft commit or gitlink change.

## Next round, only after user says continue

1. Finish workflow-pin RamBlock/Adreno implementation comparison and actual resolver input closure.
2. Read XNU shutdown/unmount, BootLog final writers and platform reset/watchdog; extend other designated authors. No global-absence claim from this partial review.
3. Design the smallest borrowed interfaces around existing RamBlock drain/flush with explicit error receipt, all producers and DMA retirement separately proven.
4. Confirm host test authority before actual query C/C++ tests. Preserve 12 unrelated dirty entries; record-only isolated commit.
