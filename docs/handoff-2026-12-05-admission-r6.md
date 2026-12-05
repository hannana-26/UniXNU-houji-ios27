# r6：交付最小 admission 拒绝补丁草案

## 三问

1. 推进：从源码缺口清单推进到可应用的双入口补丁草案，不再只有纠错文字。
2. 证据：基线 `3a282fae942f68616c0f744bc263d4c9e4e84f63`；[补丁](<patches/r6-admission-fail-closed.patch>)与[回执](<patches/r6-admission-receipt.json>)已落库。git apply --check 成功；对隔离副本实际 apply 后逐字节等于预期；生产源未变。没有编译、运行测试、CI或实机资格。
3. 边界：这只关闭意外 admission 结果被放行的缺口；不宣称 GF_CONTEXT 已鉴权、token cleanup 已修或 GPU 已可启用。

## 改动与验收矩阵

write/sync 两入口各一行：旧条件只拒绝 CLOSED/BUSY；新条件仅允许 OK 或原有 CONTEXT 继续。OK仍tracked；CONTEXT仍不产生token；CLOSED/BUSY仍NotReady；ERROR/DISABLED/STALE/NOT_READY/MISSING/TIMEOUT/TOKEN/UNSUPPORTED及未知值都在host lock、DMA前NotReady。以上是条件表达式静态真值结论，不是运行测试。

借用的是生产已有admission分支与r5矩阵，不新造队列、不拷贝外板实现。候选保持未arm和panic通道兼容，不把完整生产延期退休草率加入两行补丁。五源/外部作者的既有核查边界沿用[r4](<handoff-2026-12-05-source-closure-r4.md>)与[r5](<handoff-2026-12-05-source-closure-r5.md>)；本轮未实施新子系统、未声称完成其他作者覆盖。

独立只读复核未发现两行条件逻辑问题：它有意拒绝所有非OK/CONTEXT结果（包括未来新增枚举），不只是GF_ERROR；不认证CONTEXT且不解决cleanup/lifecycle。初次提交前 `git diff --cached --check` 发现receipt JSON为CRLF，提交后已识别此格式问题；跟进提交统一LF并重跑检查，故首次检查不应记为PASS。

## 下一项实际推进

应用前必须把 broad CONTEXT 拆成可证明的 bypass（未初始化、可信协调器、已定义panic策略），并复用r3持久记录而非栈cleanup；否则生产所有权缺口仍在。需要独立证明初始化发布、record acquisition、callback/scheduler边界，panic保留到reset，不清gHostPanic。此草案不是完整安全修复，不挂生产构建、不直接apply生产树。

GPU planned，enabled=0；12项保护dirty、unixnu.lock/gitlink保持原状。本轮交付是代码补丁附件+静态回执，生产代码应用、编译/CI/设备操作均未授权也未执行。
