# r8：生产 legacy-entry closure / activation barrier

## 当前事实与授权

用户明确授权直接改生产源码、commit、push，不再交付隔离候选代替实施。r7 ownership 已应用生产；本轮新增生产 entry barrier 并收窄 panic 日志调用域。编译、派 CI、碰手机仍需当次授权，未执行；无 host/runtime 测试、打包或工具链安装。GPU 保持 planned，`gf_init(..., gFreezeGateEpoch, 1, 0)` 未启用。

旧 [r7 报告](<handoff-2026-12-05-ownership-r7.md>)、[补丁](<patches/r7-persistent-ownership.patch>)、[回执](<patches/r7-ownership-receipt.json>)保留为历史隔离证据，回执中的生产未变不描述 r8 当前状态；禁止重新应用旧补丁。

## 生产实现与线性化

- [FreezeEntry.h](<../drivers/ShengUfs/FreezeEntry.h>)：单个零初始化 POD uint32，最高位 Closed，低31位 active。CAS 同时检查 closed/上限并登记，最多64次竞争重试，失败拒绝。无 reset、reopen、worker、阻塞 drain 或卸载资格。
- [NativeUfs.cpp](<../drivers/ShengUfs/NativeUfs.cpp>)：读取 Unarmed 可以早于登记，但只有登记成功后才能选择 legacy。若 close 先完成，登记 CAS 必失败；若登记先完成，close 必观察 active，直到全部已登记者退出才可初始化。关闭用同字 fetch_or，非零返回 GF_BUSY 且保持永久关闭；后续调用可重试。close+zero 之后 publication CAS 唯一取得 Building；失败发布 Failed，成功发布 Ready。不存在先发布 Ready 再等旧 legacy 的窗口。
- [RootCommands.h](<../drivers/ShengUfs/RootCommands.h>)：hostWrite4k / hostSyncCache 都创建 entry scope，随后 ownership scope；逆序析构先 ownership 再 entry。每个持锁早退先 hostUnlock，正常运输返回也先 unlock 再 finish，最后 entry leave。无锁取得失败同样自动配平。Ready tracked/private 不再登记永久关闭的 legacy gate。
- [FreezeOwnership.h](<../drivers/ShengUfs/FreezeOwnership.h>)：8条静态 POD record，先 reserve 再 admit；operation/lease 始终保存于 record。只接受 GF_OK，exit 成功后才 release，全部成功才 Free；失败精确保留 Retained 并永久关池，无回收 worker。同步单 owner、不跨线程/重入，不以栈析构作为唯一凭据持久化机制。

## Panic / IRQ 调用域

普通 store、export、logfs、misc 及普通 sync 默认 FreezeOrdinary，不因全局 panic 获得 bypass。只有 native_ufs_log_write / native_ufs_log_sync 传内部日志类型；cold Unarmed 日志还必须成功 entry 登记、首个非 IRQ panic caller 的线程 cookie 匹配、真实非 IRQ，写范围严格处于 gLogRegion（export 不属于它）。锁后再次验证上下文和日志范围。

Ready/closed 后 panic 日志拒绝，不重开 legacy；因此可能丢失晚期 panic 日志，这是安全优先的明确代价。首次 IRQ panic 不绑定 owner；后续首个非 IRQ caller 可绑定，但任何 IRQ 都不借用被中断线程身份。cookie 只限制该同步日志调用域，不是任意 consumer 的授权能力。whole-LUN SYNCHRONIZE CACHE 仍不是日志范围的独立 durability/隔离回执。

使用 pinned XNU `<machine/machine_routines.h>` 的真实 `ml_at_interrupt_context()`，删除未启用宏导致的默认假 IRQ 检测。已只读核对架构分派与 arm 头的声明位于私有宏外；recipe 复用 XNU C++ record 并加入 osfmk include。**当前目标编译、声明闭包、链接和 arm64e/PAC ABI 仍未验证。** gHostPanic 全部使用 compiler atomic，abort latch 同样 atomic，不能清 panic 伪装 normal。

## 来源与独立静态审查

算法依据是 pinned XNU `ac9718fb1af618d5ce8678d0dc6e8a58f252216f` 的 masked refcount admission：同字 CAS 检查 reject mask 并递增，proc 对同字 OR DEAD 关闭，再 drain。只借线性化，不搬 baseline=1、私有 API、睡眠/wakeup 或 proc 生命周期。

完整固定源码和适用性记录：[r8 来源](<../../../work/gpu-entry-closure-r8/SOURCES-agent.md>)。包含官方/RamBlock、nian/其他 houji、community/aston、六位扩展作者实际公开表面；不把公开缺失推断为私有实现不存在。

独立 entry-review 静态审阅确认 stale-Unarmed/CAS-close 次序、两入口全部早退的 unlock/析构顺序、Ready tracked/private 及 panic 拒绝、默认参数调用域，限定目标内未发现新增严重必修项。主 agent 完整检查生产 diff，并修复 abort latch callbacks 普通读写、删除过时 FROZEN 保证注释。静态审阅不等于并发运行证明。

## 不可升级为已完成的边界

1. entry active==0 仅说明这两个 CPU 命令作用域完成，不证明控制器物理 DMA 退休、所有 reads/writers/callbacks 静默。NO_RETAINED_DMA 刻意不填。
2. W8 所有 writer 停新/drain、RamBlock dirty/private flush、真实硬件退休与 durability ACK，W9 authorized GPU consumer 尚未实现；dirty callback 仍无实际 RamBlock 参与。
3. panic 是点检查；检查后瞬时 panic 及永不返回锁/命令没有全局排空保证。停止作用域保持计数，Retained 永久保留，不能声称 unload/stop/free 安全。
4. UUID/selectVolumeSeed、OSPtr 目标 TU 模式、当前目标 ABI/PAC/成功链接仍未证。历史 host/对象/设备证据不得转移成本轮通过。

## 核验与提交状态

基线 HEAD `a78f295f3625f765951bec99715d05434cccb680`，storage 分支。保护基线 [r7 before](<../../../work/gpu-ownership-r7/before.json>)；原19保护文件、unixnu.lock、adapter/platform 四文件哈希已核对不变，无保护路径暂存。原12项无关 dirty 保留；不修改 README、gitlink 或旧候选。`git diff --check` 通过；修改后 TOML 必须立即解析并保持13个 area。

台账已同步 storage/GPU findings、evidence、next_action 与源码 paths；两次独立 tomllib 解析确认13个 area，仅允许字段改变，status/completion 保留。新证据使用存在的仓库内报告路径，不把分号源码列表当作一个文件。提交前 staged diff/check 与保护核验通过；精确 commit/push/远端 SHA 回执随操作写入工作区最新交接，本报告与生产源码同一提交存档。push 须使用 GitHub 支持的 `[skip ci]` 提交标记，避免 push 工作流；不 dispatch CI。已核对[官方跳过规则](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/skip-workflow-runs)：标记适用于 push/pull_request；本仓 porting-record 仅这两种触发，package 仅 workflow_dispatch。

最终静态源码 SHA256：NativeUfs.cpp `a49bef4197705b75b2dd4e1d9822c3b7c2136a1b94b170eaf4845946c3b855d6`；RootCommands.h `ec69cf98285eb45c4f19fdd0d08e0f084df0bb5faf4b104327d3e46ef79702fd`；FreezeOwnership.h `5dcc9ecff9a04dd5b3e6278091b4b2a80cabfb3a9a040eec36eea7885f3e9d2a`；FreezeEntry.h `b933fea89a5b86edc649a1529123d5981f52e850fe41e495e7311f19fc69b1b5`。详见[工作区静态回执](<../../../work/gpu-entry-closure-r8/PRODUCTION-STATIC.md>)。

## 可复制接续提示

```text
继续 D:\yizhishouji 的 houji SM8650 真 iOS27.0.1 24A446 arm64e UniXNU。先读基本原则.md、交接文档_最新.md、设备AGENTS/README/porting.toml及docs/handoff-2026-12-05-entry-r8.md，确认纲领并逐项状态。用户已授权生产修改、commit、push；目标是直接生产落地而非隔离候选。r7 ownership和r8单字closed+active gate已落生产hostWrite4k/hostSyncCache，cold日志panic严格调用域/owner/范围/非IRQ，Ready panic拒绝，enabled=0。先核本地/远端storage SHA及保护19/lock/vendor4和原dirty，勿重应用r7补丁。核验提交闭环后继续W8真实writer/RamBlock drain/private flush/物理DMA证据与W9 consumer；不能把entry归零或inflight归零当DMA退休。目标ABI/PAC/OSPtr/UUID selectVolumeSeed仍未证。编译、派CI、碰手机仍须当次授权；本轮未做这些。保留旧证据、README、gitlink及无关dirty；TOML当场解析，台账→交接→精确commit push并核远端，push使用[skip ci]。不小阶段停等继续，不靠文档代替代码。
```
