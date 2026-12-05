# r9 生产验证轮交接（2026-12-05）

## 当前变更与结论
- 基线 `storage` HEAD/remote：`e396e7f03432dfc9d5b94cfcbeddc74df757cd69`。r9 已提交推送为 `e6a019bf20c08dabcb247f252034ccc0c7f971c6`，本地/远端全 SHA 已核一致；本段基线仅为 r9 开始时状态。
- 唯一生产改动：`drivers/ShengUfs/NativeUfs.cpp:1749` 将非法/被 Clang18 拒绝的 `static alignas (64) uint8_t` 改成 `alignas (64) static uint8_t`。SHA256 `5ea6aad478993f40d4bbf0351bb8a71a119b8c85ff9f33ca6ef472f07769f3ac`。
- 新增 host 验证器 `drivers/ShengUfs/tests/R9HostValidation.cpp`、`run_r9_host_validation.py`。root 独立重跑于 `work/gpu-r8-validation-r9/host-agent/attempt-07-lead-clang/`，Clang18.1.3 / Ubuntu24.04.5 WSL2 / ASan+UBSan，compile=0、87/87 cases PASS。source hashes/result 见该目录。完整覆盖和失败历史见 `work/gpu-r8-validation-r9/host-agent/handoff.md`。
- 限定：host runner 仅切片 NativeUfs.cpp 指定行并组合生产 headers/functions，手动构造 host/XNU/MMIO/DMA/SCSI 替身；它不编译完整 NativeUfs TU，不验证 XNU arm64e ABI/PAC、真实目标链接、硬件 DMA ownership retirement、durability 或设备表现。race case 只检查 bounded smoke 的终态，不能声称穷尽竞态。review 还指出脚本输出事务/依赖哈希/可移植路径记录不足；未来增强，不掩盖此次已保存 evidence。

## 正式 CI 失败
- [run 47501386056](https://github.com/hannana-26/UniXNU/actions/runs/47501386056)，主仓 SHA `d1985108e1e2a8c2c418942db462da1296e8b172`，设备 SHA `e396e7f03432dfc9d5b94cfcbeddc74df757cd69`（不含本轮 alignas fix），kernel-only、`houji_ios27_defconfig`、完整 pre_build。
- Build kernel 失败。`target-attempt-1/artifacts/unixnu-houji-logs-1/component-ShengUfs.log` 末尾说 12 warnings、3 errors，但上传 artifact 没保留具体 diagnostic body。无法判定这三个错误的根因；CI 也没验证修复后源代码。
- 同目录 `kernel-bootstrap.log:9161-9194` 有 11 undefined symbols：`boot_log_rounds`, `corecrypto_kext_start`, `native_legacy_display_late_probe`, `native_legacy_display_probe`, `native_ram_block_gpu_addon`, `native_ram_block_volume_seed`, `native_source_storage_start`, `native_verified_block_manifest_sha384`, `native_verified_block_root_authorized`, `native_verified_block_volume_device`, `sheng_boot_watchdog_policy`；bootstrap 编译记录轮 link target `mach.development.bcm2837.unstripped.noctf`。见 `kernel-bootstrap.log:9199` make command。r10 固定 CI 源码复核：该 bootstrap 故意不加组件 archives，有编译记录时允许失败；此次最终带 archives 的 kernel pass 未到达，撤回“最终链接失败”的旧归因，不能加 dummy stubs。
- Summary 另独立在 `xcodebuild -version | head -n 1` Broken pipe / exit 134。它不是前两项 kernel failures 的解释。
- CI 使用 RamBlock gitlink `299ea68eadea8269f3b31183f69a236e9fc3e1d3`，不同于当前本地配置 official pin `00a6e5dd6bb1709e817e13daec7986308cfb6d0f`，也不同于旧主仓 gitlink `4be2d7e`；W8 实施必须按实际 target pin 对齐。

## W8/W9 边界
- 审计 `work/gpu-r8-validation-r9/w8-agent/AUDIT.md`, `SOURCES.md`：`hostRead4k` 可绕过 r8 gate 写 descriptors/ring doorbell；另有 init/query、firmware adoption diagnostic 等旁路。RamBlock dirty callback 仍无条件 OK；`dirty=0` 不是无脏页/耐久证明。
- r8 `FreezeEntry` 只覆盖它实际包围的 legacy write/sync CPU scope，单字 closed+active 不会关闭所有 reader/writer，也不说明控制器 DMA 已归还。
- 本轮没有 W8 生产实现、W9 GPU consumer、手机操作。保持 `gf_init(..., gFreezeGateEpoch, 1, 0)`、GPU enabled=0、`GF_E_NO_RETAINED_DMA` withheld；不能说 FROZEN ACK、durable log-only、unload safe、物理 DMA ownership returned。

## 测试与保护项
- 保护回执 `host-agent/attempt-06-final-clang/protection-checks.json`：19 protected + `unixnu.lock` + adapter/platform vendor4 baseline SHA 一致、无 protected staged。提交前再次执行 `work/gpu-entry-closure-r8/verify_protection.py`。
- 仅提交本轮精确文件：`NativeUfs.cpp`、上述两测试文件、`porting.toml`、本 handoff（r9 实际五文件提交）。workspace 报告和最新交接在设备 Git 仓之外，仅落盘，不纳入设备暂存清单。必须确认 `porting.toml` TOML parse PASS；官方 checker 当前因 cpu area 既有 evidence 缺 commit SHA 失败，不能报整表 PASS。不要碰 README、`unixnu.lock`、vendor4 或其他既有 dirty files；禁止重新应用旧 r7/r8 patch。
- 已确认工作树仍有先前用户 dirty（README、其它 UFS tests、display、TSENS等），保持原样，暂存精确 allowlist。

## 续做顺序
1. 保存/恢复 ShengUfs 的精确 compiler diagnostic，分析 3 个 errors；重查正式构建目标和 target link collection，逐个定位 11 missing symbol 定义/对象/归档/条件。修复闭包后使用新 device SHA 重跑 kernel-only CI，保存完整 logs；不把旧 CI 当作本轮修复验证。
2. 完成 W8：cover `hostRead4k`、init/query、adoption diagnostic 与所有 request producer；按 CI RamBlock pin 建接口。设计 admission/drain、timer/callback lifetime、completion tail、provider attach/stop；确保先 RamBlock admission 再 window/pool/range/host locks，不持 host lock 调 drain/flush callback；dirty/unflushed snapshot、sink-aware private flush+sync 并独立验证。
3. 取得控制器层物理 DMA ownership return 证据，再考虑任何 NO_RETAINED_DMA/ACK；不能用 software inflight=0、doorbell clear、OCS 或 whole-LUN sync代替。
4. 之后实现 W9 consumer；GPU仍 disabled，直到 W8、ABI/PAC/OSPtr/UUID `selectVolumeSeed` 与设备证据齐备。

## 交接文件
- 工作区总报告：`work/gpu-r8-validation-r9/ROUND-REPORT.md`
- host 详报：`work/gpu-r8-validation-r9/host-agent/handoff.md`
- CI：`work/gpu-r8-validation-r9/target-attempt-1/failed.log`、`artifacts/unixnu-houji-logs-1/`
- W8：`work/gpu-r8-validation-r9/w8-agent/AUDIT.md`, `SOURCES.md`
- 前一阶段设计：`docs/handoff-2026-12-05-entry-r8.md`

## 可复制提示
```text
继续 D:\yizhishouji 的 Xiaomi 14 houji / SM8650 / iOS27.0.1 24A446 arm64e UniXNU，APFS + 官方 IPSW + SHNGROOT。先读基本原则.md、交接文档_最新.md、设备 AGENTS/README/porting.toml、r8 与 r9 handoff。用户 2026-12-05 16:46 授权持续推进生产实现、测试、构建、CI、commit/push，每轮报告；手机操作继续等明确“开始”和准备确认，不刷非 userdata、不 erase/format/set_active。当前已提交推送的 storage HEAD 为 e6a019bf20c08dabcb247f252034ccc0c7f971c6；r9 唯一 production 改动 NativeUfs.cpp:1749 alignas 声明顺序。r10 更新以最新交接和 work/gpu-r10/CHECKPOINT.md 为准。host extract harness 独立 87/87 PASS 但不等于完整 TU/目标 ABI/硬件；CI 47501386056 在旧 device SHA 失败，ShengUfs artifact 只有“3 errors”无具体行，kernel-bootstrap link 有11 unresolved，Summary 另外 Broken pipe。先解开目标对象/归档/link map与精确编译诊断，再对新源重跑目标 CI。W8 audit: hostRead4k等绕过 gate，RamBlock dirty callback unconditional OK；实际 CI RamBlock=299ea68，与本地 official pin 00a6e5d不同。实施完整 W8 admission/drain/dirty snapshot/private sink flush+sync/物理DMA ownership证明，完成后才W9；GPU始终disabled，NO_RETAINED_DMA不准声称。保护19/lock/vendor4，原有 dirty files全部保留，精确暂存 allowlist；TOML立即 tomllib 验证，官方 record checker 当前在既有 cpu evidence 缺commit SHA处失败。交接、报告与完整日志均在 work/gpu-r8-validation-r9/。不要重应用r7/r8旧补丁，不得把 host/whole-LUN sync/software active=0 当成 durability 或硬件DMA证明。
```