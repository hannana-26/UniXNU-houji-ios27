# r7：持久 ownership 与显式入口组合候选（历史快照）

> **2026-12-05 r8 更新：**用户已明确授权生产修改、commit、push；r7 ownership 已应用生产，并新增单字 legacy-entry closure/activation barrier、收窄 panic 日志调用域。下文“生产未应用/未授权/隔离候选下一步”仅描述 r7 当时状态，不再是当前限制；当前实现、未证边界及接续以 [r8 生产交接](<handoff-2026-12-05-entry-r8.md>)为准。旧补丁和回执保留原字节作历史证据，不覆盖或重新应用。

## 本轮实际推进

从 r6 两行条件补丁推进到三个文件的组合候选：[补丁](<patches/r7-persistent-ownership.patch>)、[静态回执](<patches/r7-ownership-receipt.json>)。补丁针对基线 `e8a808cdb5a562cd602deaa3b69ecdb019727084`，新增 FreezeOwnership.h 并修改 NativeUfs.cpp / RootCommands.h；**仅交付补丁附件，生产源未应用**。GPU 仍 planned，生产 `gf_init(...,1,0)` 不变。

- 复用 [r3 既有策略](<../../../work/gpu-ram-retirement-r3/run-9w6cbkho/retirement.h>)：8 个预分配持久 POD record，先 CAS reserve 再 admit；不是重做 host fixture。没有引入历史 timer、readers、worker 或扩大为 64 的“并发证明”。
- operation/lease 直接保存到 record。单 scope 同步独占，不可跨线程、重入、复制或移动；析构也须在 host unlock 后。只有 host_exit 成功才清 lease，随后 release 成功才 Free；非 OK 保留精确凭据到 Retained 并关闭池。没有 drain worker；永久 panic 可永久保留，禁止清 panic 伪造 normal。
- 所有 gf_admit 非 OK（包含 CONTEXT 和未来枚举）均拒绝；显式入口区分 Unarmed、PanicCompatibility、Private、Tracked、Rejected。协调器真实 sink 必须在 callback 内验证，再在 host lock 内验证；不是仅靠 volatile cookie。
- 初始化 CAS 发布 Building/Ready/Failed；Building/Failed 不走 legacy。此处只处理存储可见性，**不实现在线 arm**。既有 Unarmed 入口可在发布后继续，外部必须先关闭并排空全部 legacy 入口，当前无该 barrier 接线。
- inspect 不再把软件 inflight==0 当作物理 DMA 退休，候选刻意不填写 NO_RETAINED_DMA，所以不具备 FROZEN ACK 资格。

## 所有退出路径（静态审阅，不是测试）

| 路径 | 持久 ownership 与锁顺序 |
|---|---|
| 参数/窗口初检失败 | 无 scope、无 admission、无 DMA |
| Building/Failed/Private sink 失败 | 拒绝；无新 token |
| 8 record 已满或池关闭 | begin false → NotReady；绝不 legacy fallback |
| gf_admit 非 OK | 当前 adapter 源码合同不生成 token；释放 Reserved；返回失败 |
| admit OK，closed 复查失败或 enter 失败 | record 中已有 operation；锁外 finish，成功退休或 Retained |
| enter OK，hostLock 失败 | record 中 operation+lease；未持锁，析构走 exit→release |
| 锁后 validate/closed/ready/poison/window 失败 | hostUnlock 后析构走 exit→release；DMA 前拒绝 |
| transport 返回成功或错误 | hostUnlock 后显式 finish；保留原 transport 错误；transport 成功但退休失败转 NotReady |
| exit 非 OK（包括 CONTEXT） | 不调用 release；精确 operation+lease 留在 Retained |
| exit OK、release 非 OK | 清 lease，保留 operation；Retained；不 Free |
| 全部成功 | 最后一次访问 record 为 Free 发布；析构幂等，不再次退休 |
| panic 不再返回 | record 自 admit 前即存在，不依赖栈析构才保存凭据；仍无恢复/安全重启承诺 |

`allowedLocked` 和 closed 是点检查，不是严格全局 stop-new/DMA barrier。8 条仅为有界背压，不能证明实际并发上限或公平性。

## 独立审查与纠错

r7-ownership / r7-bypass 查原代码合同，r7-final-review / r7-review-b 查候选。已纠正：不复制 r3 中先读 readers 再 CAS 的跨代 TOCTOU；不先发布 Retained 再修改 payload；避免 C++17 inline variables；明确单 owner 非重入及所有析构出口 unlock 合同。代码使用静态 POD + 编译器原子 builtin，4-byte lockfree static_assert 只是将来的编译约束，不是已验证 arm64e ABI；原有 coordinator 64-bit builtin 同样待目标资格。

审查提出并保留的阻断：在线 activation race、全局 panic compatibility 未限定为获准日志、真实 IRQ 检测默认未启用、全局 gHostPanic/abort/readiness 既有并发合同未闭合、stop/free 缺 entry closure / reader lifetime / DMA retirement。静态存储不等于卸载安全；本候选只能要求 core/pool 永久存活，不能建立 unload 资格。原有 normal-context 点检查也不能保证之后不 panic 或不会永等锁。

## 证据、错误与范围

静态 `git apply --check` 成功；对隔离生产副本实际 apply，三个输出逐字节等于候选；生产六个输入 hash 不变。回执记录补丁/候选 SHA256。无编译、host/runtime 测试、CI、打包或设备操作；r3 历史 41 PASS 未重跑且不转移给 r7。初次回环脚本使用 Windows 默认 GBK 读取 UTF-8 失败，在任何补丁写入前停止；改为显式 UTF-8 后成功。一次定点 edit 未命中只报告失败，随后在读取的候选文本上作精确修改。提交前 diff --cached --check 又拒绝补丁中仅含空格的空白 context 行；已改用 git 接受的空 context 行，重新实际 apply/字节比较及 diff 检查均通过，没有越过失败继续提交。

五源顺序复读 [既有五源审计](<../../../work/gpu-ufs-lock-five-source.md>)及 [r3 来源说明](<../../../work/gpu-ram-retirement-r3/SOURCES.md>)：①官方同 SoC 是 32 queue，不能移植为本 slot0 并发资格；②nian houji 与③其他 houji 的已查 active 路径多为旧只读；④同代/community 与⑤aston 的 panic 失败继续 DMA 只能作反例。本轮借用本地 r3 ownership 算法，不借外板硬件初始化。扩展作者 breezeczz/jelly10086/zus12873/rponeawa/dinnerabc/8c8fyv9 并未完成全新全仓扫描，不声称全覆盖；xigua 固定公开源/私有未知界限继续见 [r4](<handoff-2026-12-05-source-closure-r4.md>)。

## 下一步（不是“等用户再说继续”）

已授权范围继续做独立的 activation entry-barrier 候选：统一 Unarmed 与 Tracked 的入口登记/关闭/退出计数，使 arm 不能绕过已进入的 legacy 写者；保留 offline fallback，不新增硬件动作。随后为 panic 入口增加可证明的调用域，不把所有 store/sync 都当 panic 日志。不要再靠反复整理报告替代代码推进。

生产应用、编译/host测试、CI、打包、手机/GPU操作仍未授权；需要明确授权后才执行。全 writer / RamBlock drain / private sync / physical DMA retirement / W9 consumer、UUID/selectVolumeSeed/OSPtr、当前目标成功链接仍未完成。最新状态与完整接续提示见 [工作区交接](<../../../交接文档_最新.md>)。
