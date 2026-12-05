# GPU-A 生产 token 所有权定点审查 r5（2026-12-05）

## 三问

1. 确认：生产源码仍没有可证明的延期退休闭环；本轮新增确认了 `GF_ERROR` admission 分支和 panic 后永久 `gHostPanic` 对清理路径的限制。GPU 仍 `planned`，生产 `enabled=0`。
2. 依据：设备 HEAD 起点 `cb3c45fc6d6fb671fefa04005e2e57e9fc0e4dcc`；源码行号、既有 r3 host 候选和上一轮报告如下。本轮只读源码与旧设计，未编译、未重跑测试、未派 CI、未碰手机/GPU。
3. 纠正：从“GF_OK 以外都只是 GF_CONTEXT/关闭”纠正为“`gf_admit` 还可能返回 GF_ERROR，当前调用会误走 legacy”；从“normal worker 可最终排空”纠正为“panic 永久置位后 cleanup hook 对所有线程都返回 context，不能宣称正常排空”。

## 分支矩阵：RootCommands 现状

[hostWrite4k](<../drivers/ShengUfs/RootCommands.h#L345-L392>) 与 [hostSyncCache](<../drivers/ShengUfs/RootCommands.h#L395-L438>) 都先调用 `freezeGateAdmit`。只有 `GF_CLOSED/GF_BUSY` 返回 `NotReady`；只有 `GF_OK` 置 `freezeTracked`，随后 `gf_host_enter`、host lock、锁后 `gf_host_validate`、命令、`gf_host_exit`、unlock、`gf_release`。因此：

- `GF_OK`：operation 与 lease 均为本地所有；每条普通退路应先 exit lease，再 unlock，再 release operation；当前 enter 失败、host lock 失败、validate/ready/poison/window 失败都有不同程度的 cleanup，但返回值被忽略。
- `GF_CONTEXT`：当前按 legacy 走；这是仅在 gate 未 arm、panic/IRQ、或授权 coordinator reentry 时才允许的 no-token bypass，不能把所有非 `GF_OK` 当作 context。
- `GF_ERROR`/`GF_NOT_READY`/`GF_TOKEN`/其他结果：当前同样按 legacy 走，可能绕过关闭/失败语义；最小适配必须只允许明确列出的 bypass，其余拒绝并保留失败原因，不能凭 enum 名称猜测。
- `gf_admit` 实现 [freeze_adapter.cpp:33](<../drivers/ShengUfs/freeze_adapter.cpp#L33>) 在 `next_serial` 溢出时执行 `fail_locked(GF_ERROR)`；所以这不是理论上永远不会出现的返回分支。

`gf_release` 在 [freeze_adapter.cpp:34](<../drivers/ShengUfs/freeze_adapter.cpp#L34>) 仅正常上下文且没有 live host lease 时退休 operation；`gf_host_exit` 在 [freeze_adapter.cpp:37](<../drivers/ShengUfs/freeze_adapter.cpp#L37>) 只退休 lease。`GF_CONTEXT` 明确要求保留 operation/lease 给后续正常线程，不能在 caller 里无条件 release 或伪造成功。

## panic 与生命周期硬边界

[RootCommands.h:322-336](<../drivers/ShengUfs/RootCommands.h#L322-L336>) 的 `gHostPanic` 初始为 false，panic 后由 [NativeUfs.cpp:1838-1843](<../drivers/ShengUfs/NativeUfs.cpp#L1838-L1843>) 永久置 true；本定点实现没有清零路径。`freezeGatePlatformIsIrqOrPanic` [NativeUfs.cpp:1723-1730](<../drivers/ShengUfs/NativeUfs.cpp#L1723-L1730>) 随后会把所有线程报告为 panic（除非未来授权且证明了额外上下文钩子，但当前 gHostPanic 已足以触发）。因此 host exit/release 在 panic 后返回 `GF_CONTEXT` 是预期保留，不是可安全重试直到 Free；候选退休池的 normal worker 模型不能直接套用。

[NativeUfs.cpp:1735-1754](<../drivers/ShengUfs/NativeUfs.cpp#L1735-L1754>) 中 `freezeGateEnsure` 只由 `native_ufs_freeze_arm` [1791-1795](<../drivers/ShengUfs/NativeUfs.cpp#L1791-L1795>) 调用；本仓搜索没有 arm/close/finish/authorized 的其他 caller，只有定义。`gf_init(..., enabled=0)` 会让 close 返回 `GF_DISABLED`，但不阻止已 arm 后的 `gf_admit` 跟踪；这些是潜在路径边界，不是实机已触发证明。

## 完整分支与生命周期矩阵

定点审查得到的 `hostWrite4k` / `hostSyncCache` 对称分支为：初始参数失败时无 op/lease/lock；`GF_CLOSED/GF_BUSY` 无 token 直接拒绝；`GF_CONTEXT` 无 token，只有 gate 未初始化、已授权 coordinator reentry 或平台非 normal 才能走 legacy。`GF_OK` 后 operation 已拥有、lease 尚无：`gf_host_enter` 失败直接返回而 operation 未 release；enter 成功后 host lock 失败、validate 失败或 ready/poison/window 复查失败，都会尝试 exit、必要时 unlock，但 operation 没有 release。命令正常返回也不代表清理成功：必须 exit 成功再 release 成功才全退休；exit/release 任一返回 `GF_CONTEXT/GF_BUSY` 都保留相应凭据。

host lock 的 panic 分支在 [RootCommands.h:326-336](<../drivers/ShengUfs/RootCommands.h#L326-L336>) 尝试 200000 次后返回 false，不能按旧注释说成“无锁继续发命令”；两处 throat 的 held=false 分支确实提前返回。锁后才进入 DMA/UCD 工作，但 point-check 不能覆盖持锁中途发生 panic。

`gf_core` 固定 64 slots/host_serial；`gf_admit` 不检查 enabled，`gf_close` 才因 enabled=0 返回 `GF_DISABLED`。`reconcile_locked` 只清 coordinator/callback 状态，不退休 token；`drained` 需 inflight=0。NativeUfs 的 `freezeGateEnsure` 只有 arm 定点调用，static claimed/ready/pointer 依赖“并发 consumer 前单线程”注释，失败后不重试；没有增 epoch、reinit 或 shutdown API。NativeUfs::stop 只 reset 实例字段并调用父类 stop，不关闭 gate、不 drain、不回收全局 core/lock/gHost；窗口 free 也不接 gate。全局静态寿命不能当成可卸载寿命证明。

生产各 `storeWrite/sync`、`logfsWrite/sync`、`miscWrite`、`logWrite/exportWrite/logSync` 调用的是独立 throat admission；不能由此推出整个 overlay flush 被一个 operation 覆盖。hostRead4k 仍不进 freeze。panic 后 `gHostPanic` 永久置真，真实 normal worker 可能永远收到 `GF_CONTEXT`，所以候选的 normal drain 不能承诺最终排空。

## 最小适配约束（设计，不是实现授权）

1. 将 admission 结果分类写成显式函数/表：`GF_OK` 才建立 owned operation；只在有明确 coordinator/private 或 gate-unarmed 合同且可证明无 token 时允许 bypass；所有其他结果拒绝，不得 legacy fallthrough。
2. 普通线程每个 `GF_OK` 分支都必须有可审计的 lease/operation ownership cleanup；任何 `GF_CONTEXT` 结果都进入持久记录/失败关闭，直到已证明的 shutdown/reboot boundary，不清 `gHostPanic` 冒充 normal worker。
3. 生产延期池必须绑定实际 registry/provider/对象引用、动态 callback/timer 生命周期和真实 scheduler quiescence；r3 host 候选的 8 records、`schedulerQuiesced=false`、`canFree=false` 只能作为策略/测试输入。
4. GPU 消费者仍不存在，不能调用 `native_ufs_freeze_authorized`；不能因 latent API 或 query/status 把 GPU 变成 enabled。

## 证据边界与下一步

上一轮 [r4报告](<handoff-2026-12-05-source-closure-r4.md>) 已记录 xigua public phase 未闭合、UUID/selectVolumeSeed 和 OSPtr 未确认。r5 不改源码，只新增上述生产分支与生命周期限制。下一轮若获授权，先设计并审查 admission 分类和持久 ownership 记录的接口，再决定是否提交代码；不得先扩容 host fixture 或清理 panic 标志。保持 12 项保护集、`unixnu.lock`、gitlink 不动。
