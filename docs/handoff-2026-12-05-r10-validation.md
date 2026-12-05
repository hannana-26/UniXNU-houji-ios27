# r10 host evidence and target API compatibility

## Confirmed / evidence / overturned
- Host attempt04 compiled with Clang18.1.3 ASan/UBSan and passed 87/87; independent read-only review checked 13 source, three generated and executable hashes. Deterministic close test holds 32 entries, rejects 32 late entries, then drains. Missing compiler under python -O records failed state; existing evidence directories refuse overwrite.
- Official fork run [47507638328](https://github.com/hannana-26/UniXNU/actions/runs/47507638328), workflow f8ee9ad60ab4464157b3f9080b985d919e7674ae, device e6a019bf20c08dabcb247f252034ccc0c7f971c6, failed compiling NativeUfs. Complete 9908-byte source log reports undeclared OSSafeRetain at 2228 and deprecated OSSafeRelease under Werror at 2230. Only IOBlockStorageDevice objects exist; NativeUfs object, source archive and final kernel link were not reached.
- Bootstrap's 11 undefined symbols are an intentional archive-free compile-record pass, not a failed final link. Old run used pre-alignment-fix e396 and omitted diagnostic bodies; its three errors cannot be retrospectively attributed.

## Production change and applicability
Preserve successful nonnull OSDynamicCast and balanced temporary lifetime pin: use block->retain() and OSSafeReleaseNULL(block). Pinned XNU ac9718fb1af618d5ce8678d0dc6e8a58f252216f OSObject.h:345–375 declares retain/release; OSMetaClass.h:456–464 deprecates only OSSafeRelease and defines NULL variant. No suppression, dummy stub or authorization-policy change. NativeUfs SHA256 after edit: 270bca471e03cd5310032c5af9d77a42dc590d205511c14972b81249e85f539e.

Five-source and expanded applicability records remain workspace work/gpu-ufs-lock-five-source.md and work/gpu-entry-closure-r8/SOURCES-agent.md. Current component catalog describes SM8550/reference sheng, not this SM8650's qualification. Actual selected iOS profile pins above XNU and arm64e, builder enables NATIVE_VERIFIED_BLOCK. Same helper in aston b8832d72e731349c948e82f68c8fbdfc9501ae1d:1905–1911 and fuxi-oddlylabs 6733bad01931a98b60a3f37bae6705af75032bde returns without a local pin; that is not adopted as a lifetime fix. Other houji's read-only slot0 paths and external GPU/RamBlock lifecycle examples do not supply this missing API. Reuse pinned XNU API rather than inventing retain macro. Provider must already be alive at entry; this pair does not make a stale incoming pointer safe.

## Exact scope / next
Commit allowlist: NativeUfs.cpp, two R9 host test files, porting.toml, corrected r9 handoff and this handoff. Preserve unrelated README/UFS tests/display/TSENS/scripts dirty. Lock, protected19 and adapter/platform4 unchanged. Workspace reports are outside this device repository.

Next target run must pin the new commit and reuse diagnostic workflow and full official fixture/IPSW/seed prebuild, kernel-only. Host source-slice evidence predates this unrelated authorization-helper edit and does not test it; target rerun is pending. W8 all-producer admission, RamBlock actual CI pin299ea68 dirty/private flush/timer/provider/callback tails and physical DMA return remain incomplete. W9 withheld; GPU disabled, NO_RETAINED_DMA withheld. No phone operation, durability, full ABI/PAC or runtime claim.

## Continuation
Read workspace latest handoff and work/gpu-r10/CHECKPOINT.md plus ci-report.md. Collect actual-pin RamBlock audit, finish precise commit/push and record full remote SHA, dispatch fixed-SHA target validation, inspect complete errors/object hashes/archive members/final link separately. Do not repeat old patches or infer physical DMA retirement from CPU scope counts/doorbells/OCS. Phone boot still needs explicit start/readiness; never flash non-userdata partitions.
