# Founder/workflow 源码研究 r2 — 2026-12-05 12:15 +08:00

## 三问与边界

1. **确认了什么（源码实锤）**：workflow 固定 RamBlock/Adreno 的实现与 fork-main 不同；resolver 的显式 OS source commit 会盖过 lock；正常 XNU shutdown 和本地 BootLog→PE→PSCI 接线确实存在。仍没有把所有 writer 停止、private sync、DMA 退休串成 houji W8/W9 的证据。
2. **凭什么信**：以下固定 commit、实现行号、SHA256 和只读命令输出交叉核对。没有编译、运行 C/C++ 测试、打包、CI dispatch、GPU 上电或手机操作；TOML 解析和 git diff 检查仅是记录校验。
3. **推翻什么**：737f6da 的 stop/drain/two-sync 不能套给 workflow 4be2d7e；IOStorageFamily 不能只按 lock e45fbe3 归因；本地不是没有安装 halt hook；panic 锁超时不是无锁发 WRITE/SYNC。源码事实不等于目标产物、二进制 ABI 或硬件成功。

保持目标 houji/SM8650、iOS 27.0.1 24A446 arm64e、APFS+官方 IPSW+SHNGROOT、GPU-A 优先；生产 `enabled=0`，GPU status 不提升。

## 1. 输入身份及可复核命令

| 输入 | 固定版本 |
|---|---|
| 本轮设备基线 | `b34ea20f03670e61d61ecae221d81976cf312baa` |
| rponeawa sheng | `68800685763d755c368775b848dd703fb3f8a3ce` |
| workflow 工具树 | `82b847c4ac3f68a57024b3082ffa3a03442defd9` |
| workflow RamBlock | `4be2d7eb05ef5a98126c91e0302c149140c0e3e1` |
| 对照 fork-main RamBlock | `737f6dae119ef11990e77dc06bcead945098865e` |
| workflow Adreno740 | `6fa7bae2a5b3b523e790eb3e0348af4d98969e4d` |
| 对照 fork-main Adreno740 | `54b41b8f59e90a167f6f75160739c5f825945fbc` |
| ArmSmmu4K（两工具树相同） | `83969cd874503e65997ff7639f7dcf3d0a92cd17` |
| SM8550 common | `a9f45dc60c035084b95463781538380f4c3606c9` |
| 实读 XNU 独立 feed | `ac9718fb1af618d5ce8678d0dc6e8a58f252216f` |
| 实读 IOStorageFamily 独立 feed | `7edb88fbae296fb7c8ce2f64e115e116e566d51c` |

只读命令（在 `D:\yizhishouji`）：

```powershell
git -C work/rponeawa-review-r2/trees/RamBlock rev-parse HEAD
git -C work/rponeawa-review-r2/trees/Adreno740 rev-parse HEAD
git -C src/UniXNU-official/out/feeds/xnu-3199e8bc rev-parse --show-toplevel
git -C src/UniXNU-official/out/feeds/xnu-3199e8bc rev-parse HEAD
git -C src/UniXNU-official/out/feeds/IOStorageFamily-a4f5240a rev-parse HEAD
Get-FileHash work/rponeawa-review-r2/trees/RamBlock/NativeRamBlock.cpp,work/rponeawa-review-r2/trees/RamBlock/PersistOverlay.h -Algorithm SHA256
git -C src/UniXNU-houji-ios27 status --porcelain=v1
git -C src/UniXNU-houji-ios27 diff --check
```

输出：HEAD 与上表一致；两个 feed 是独立 git root，不是误读外层 HEAD；workflow NativeRamBlock SHA256=`17DCB4BAC69E46346D5B100AC64A9371EC61281A4F84504E4D2F74F9E123A2E1`，PersistOverlay=`D3DE39A34BFEAE5B2235A7BDDE8653B658B395CD869300190C690E8B4F13616B`。研究 clone 的浅历史 ancestor 检查返回 1，不建立祖先/后继关系；本文只比较固定快照，未证明完整历史关系。

## 2. Resolver/构建入口：已确定规则，未冒充产物闭包

- [sheng board](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-sheng/board.toml#L1-L22>)选择 SM8550/iPadOS27 和 archive 顺序；[package shell](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-sheng/scripts/package.sh>)委派官方 CLI release。参考板不是 houji，不改变本任务 iOS 目标。
- [feeds resolve](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/feeds.py#L130-L205>)优先 CLI/local、device、SoC、base，最后 git source；[components resolve](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/components.py#L98-L136>)保留已有 module，仅没有时取 populated base 或 catalog fallback。catalog/gitlink 本身不证明所有运行环境均选该源码。
- [OS profile](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/profiles/os/ipados-27.0.1-24A446/profile.toml#L69-L76>)显式 IOStorageFamily=`7edb88f...`；[read_sources](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/feeds.py#L38-L78>)合并 source，[pinned_revision](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/feeds.py#L238-L243>)在 schema2 优先 entry.commit 而非 lock。因此无更高优先 override 时选 7edb，而非 lock 中 e45fbe3。已读 feed 与该显式 pin 相符，仍不宣称实际 CI 已编译它。
- [tree assemble](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/tree.py#L46-L103>)链接 resolved modules；[kernel archives](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/kernel.py#L105-L164>)按依赖/位置展开并执行 recipe。[build-arm-driver](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/build-arm-driver.py#L25-L41>)对 arm64e ShengUfs 委派 source-storage，并依赖真实 XNU compile record，不是任意主机 C++ 编译等价物。
- [source-storage](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/build-sheng-source-storage.py#L64-L105>)用 resolved storage/package/policy；声明二进制 ABI 另行验证。真实 generated include/OSPtr 宏、最终 TU 选择、patch 是否施加仍未核完。
- [release --check](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/cli.py#L288-L316>)会 fetch IPSW/source、写 defconfig，故本轮没有执行；不是无副作用纯读命令。[status --json](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/cli.py#L227-L256>)可报告 resolved paths，但本轮未伪造其输出；[manifest](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-workflow/scripts/unixnu/pipeline.py#L27-L47>)记录 module revisions 与产物 hashes 的源码存在，不等于已拿到合格 manifest。
- UEFI 未显式 ref、实际 local overrides、二进制 ABI 和最终 compile records 仍是完整构建闭包缺口。历史绿色 lab 只 export/local-inputs、images skipped 的结论不变。

## 3. RamBlock：两个版本不可混用

[workflow NativeRamBlock](<D:/yizhishouji/work/rponeawa-review-r2/trees/RamBlock/NativeRamBlock.cpp#L182-L185>)的同步直接返回 online success；[IO 主体](<D:/yizhishouji/work/rponeawa-review-r2/trees/RamBlock/NativeRamBlock.cpp#L260-L355>)全程 gate 串行，direct IO/overlay 写直通，stop 在 gate 下 online=false 后调父类。它会等待当前 gate critical section，但 completion 在 unlock 后，不能把它说成等待所有回调/所有 producer 的生命周期协议。

[workflow writeRun](<D:/yizhishouji/work/rponeawa-review-r2/trees/RamBlock/PersistOverlay.h#L127-L145>)先写 data，再写 bitmap，没有自身 data-sync→bitmap-sync 两阶段 flush；是否持久化依赖 provider write/FUA 契约，不能只凭注释“durable”认定。该版本无 fork-main 的 timer/inflight/range-bit-flush locks/flushStore。

[对照 fork-main stop](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU/drivers/RamBlock/NativeRamBlock.cpp#L590-L629>)确有永久 stop、inflight wait、flush 和释放；[其 overlay](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU/drivers/RamBlock/PersistOverlay.h#L139-L199>)含双 sync。上轮两核心文件与本地生产同 hash 的结论仍有效，只撤回把这些能力迁移归因到 workflow pin 的读法。局部永久 stop 仍不等于可恢复 W8 freeze 或 GPU 授权 ACK。

## 4. Adreno：确有生命周期，但不足以授权 houji GPU-A

以下均为 workflow 6fa7bae：

| 源码证据 | 已有能力 / 限制 |
|---|---|
| [Submit:319–364](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoSubmit.cpp#L319-L364>) | job completion 后 retire handles、跟踪 queue/range outstanding；detach 拒绝 poisoned/outstanding |
| [Submit:694–714](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoSubmit.cpp#L694-L714>)、[UserClient:160–187](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoUserClient.cpp#L160-L187>) | waitAll/waitRange 按 fence drain，releaseAll 等 range 后 free；closeQueue outstanding 时 Busy |
| [Memory:312–382](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoMemory.cpp#L312-L382>)、[Vm:364–448](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoVm.cpp#L364-L448>) | 引用/quarantine 阻止 release；unmap 拒绝有 jobs，更新 SMMU 后 retire 引用；descriptor/cache 生命周期存在 |
| [Submit:777–860](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoSubmit.cpp#L777-L860>) | 区分 per-ring completed fences，restart 后恢复 ring/重放；失败 poison |
| [Ring:523–539](<D:/yizhishouji/work/rponeawa-review-r2/trees/Adreno740/NativeAdrenoRing.cpp#L523-L539>)、[board restart:1650–1686](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-sheng/package/GpuPowerProbe.cpp#L1650-L1686>) | GBIF/RBBM busHalt ACK→SW reset→gpuHwInit→rings/CP；这是同 GMU 恢复，不是电源 collapse/warm boot |

相对 54b41b8，workflow 没有后者 Submit:510–522 的 poisoned-process local job drop、Pool:274–320 的 grant/view 最后引用退休、Submit:969–981 的 waitOnRing 循环 driveSwitch，也没有同等丰富 VM fail/quarantine 诊断。不能称两个版本生命周期等价，更不能从 A740/SM8550 的实现推导 A750/SM8650 适配成功。SMMU 独立脚本 `software_peer_only / kernel_integrated=false / active_hardware_mapping_qualified=false / hardware_ready=false` 边界不变。

## 5. 关机、最终 writer 与 reset

- [XNU kern_shutdown:186–355](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/bsd/kern/kern_shutdown.c#L186-L355>)有 shutdown CAS、swap/通知、sync/unmount、buffers、host_reboot。RB_QUICK 跳过通常卸载，panic 是另一支。不是任意复位都先走正常序列。
- [vfs_unmountall:4318–4363](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/bsd/vfs/vfs_subr.c#L4318-L4363>)反序/force/retry，超时记录后返回；[vfs_syscalls:3095–3136](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/bsd/vfs/vfs_syscalls.c#L3095-L3136>)执行 drain/sync/flush/unmount，普通 sync 使用 MNT_NOWAIT。现有 [只读卸载补丁](<../patches/xnu-12377/aston-reboot-readonly-unmount.patch>)不等于被实读原始 XNU 已应用；须另查生成树 patch list。
- [machine:197–220](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/osfmk/kern/machine.c#L197-L220>)、[PEHaltRestart](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/iokit/Kernel/IOPlatformExpert.cpp#L998-L1114>)、[rootDomain](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/iokit/Kernel/IOPMrootDomain.cpp#L6067-L6172>)的 shutdown/quiesce 通知不是 UFS/NVMe/GPU DMA retirement receipt。
- [IOStorageFamily:243–307](<D:/yizhishouji/src/UniXNU-official/out/feeds/IOStorageFamily-a4f5240a/IOBlockStorageDriver.cpp#L243-L307>)只对非写保护 media 请求 provider doSynchronize(0,0)，另线程最多等约 5s，超时仍向父类报完成。不是无限等待保证。[本地 UFS:1887–1904](<../drivers/ShengUfs/NativeUfs.cpp#L1887-L1904>)报告写保护、sync 仅返回 online，不实际发 cache command；[stop:2716–2721](<../drivers/ShengUfs/NativeUfs.cpp#L2716-L2721>)释放 maps/descriptors，未见显式全域 admission-close/inflight wait/controller halt/bus drain。
- [BootLog:2087–2135](<../package/BootLog.c#L2087-L2135>)周期写 slots/message/header 并 sync，再调用 logfs；超时可直接 reset。[panic:2141–2170](<../package/BootLog.c#L2141-L2170>)有 panic state/header/sync，但本地未见新版 sheng 的 boot_log_panicked writer 握手。[HoujiLogFsCore:184–210](<../package/HoujiLogFsCore.h#L184-L210>)payload→flush→header→flush→readback 是局部事务，不是所有 writer 最终屏障。
- **纠错**：[BootLog:2214–2232](<../package/BootLog.c#L2214-L2232>)首次 tick 在 sheng-log gate 前调用 `houji_halt_restart_install()`；[安装函数:2206–2211](<../package/BootLog.c#L2206-L2211>)只在无先存 PE hook 且参数允许时安装。故源码上有正常 PE halt→PSCI 路径。实际 TU 是否链接、monitor 是否启动、是否已有其他 hook 仍未证实；早期产物可能用另一 BootLog 副本，不能用本地文件存在证明目标产物内容。
- [PSCI hook:2187–2203](<../package/BootLog.c#L2187-L2203>)正常 halt/restart 发 SMC，panic types 拒绝；DSB 不是各设备 DMA 已退休证明。[直接恢复 reset:1974–1992](<../package/BootLog.c#L1974-L1992>)独立写 BCB/logfs 后 PSCI。
- sheng [BootReset:104–161](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-sheng/package/BootReset.c#L104-L161>)为 Gunyah watchdog SMC/ping 和 bootloader cell verify→PSCI；[新版 BootLog](<D:/yizhishouji/work/rponeawa-review-r1/UniXNU-sheng/package/BootLog.c#L2720-L2834>)有 panic writer 协调、clean_reboot 和 40s direct fallback。均只是可借参考，未移植/验收。
- **纠错**：[RootCommands:326–336](<../drivers/ShengUfs/RootCommands.h#L326-L336>)panic lock 200000×1µs 后返回 false；[WRITE:365–370](<../drivers/ShengUfs/RootCommands.h#L365-L370>)及 [SYNC:414–419](<../drivers/ShengUfs/RootCommands.h#L414-L419>)检查 false，早于 buffer/DMA/hostScsiDir 返回 NotReady。322–323 的无锁继续发命令注释已过时，不能覆盖实现；不改源码也不撤销原有 fail-closed 修复。

## 6. 未完成项和下一步

1. W8 没有 production orchestrator/unified RamBlock+UFS admission close/drain/private sink flush；hostRead 未纳入；软件零计数不证明硬件静默。W9 没有 GPU authorization consumer，query 不得当 ACK。
2. UUID borrowed getProperty、OSPtr 实际宏、selectVolumeSeed borrowed property/raw provider/attachStore 副作用、RootCommands admission early-return leak 仍未修。GF_CONTEXT 需可延期退休的所有权，不能无条件 release。
3. 下一次“继续”：优先补实际 compile/TU/hook owner 和未覆盖指定作者源码，区分源码只读与需要额外授权的编译/CI；再设计最小生命周期修复。不得因本轮关机链存在就 GPU 上电。
4. 指定其他作者的跨仓全实现覆盖本轮仍未完成；不把关键词无命中/浅克隆/未缓存解释成“没有实现”。不声称所有仓库已审完。

## 7. 记录交付与保护集

本轮只改记录，按 porting→最新交接→隔离 commit/push 收尾；TOML 解析输出 `TOML PASS; areas=13; GPU status=planned`。12 项原保护状态必须保持：README、三个 ShengUfs tests、LegacyDisplayProbe、build-gop 脚本六个 tracked 修改；TSENS handoff、两个 HoujiTsensReadOnly 文件、package/tests/、两个 TSENS scripts 六个 untracked 项。未改 driver、gitlink、seed、payload 参数；最终提交 hash 由最新交接收录。

接续提示见 [最新交接](<D:/yizhishouji/交接文档_最新.md>)。本轮结束后等待用户“继续”，不自动进入下一轮。
