# GPU-A 定点源码闭包 r4（2026-12-05）

## 三问

1. 确认：公开 xigua phase 依赖仍未闭合；当前设备 token 早退缺口仍在，但历史主机延期退休候选已经存在。没有当前目标编译成功证据，GPU planned、enabled=0。
2. 依据：设备起点 579a397c65c36d4f2c72d10615783563e3888919；本轮只读源码/既有日志，无编译、测试重跑、打包、CI、手机或 GPU 操作。台账同步于 [porting](<../porting.toml#L246>)。
3. 纠错：“没有延期实现”必须限定为生产未接入，不能抹去历史 host 候选；公开 phase 缺定义不能推断私有代码不存在；旧失败 MJ、archive 路径和通知都不能升级为目标对象、成功链接或 DMA 退休。

## 目标产物与 OSPtr

实际 package root 仍是 UniXNU-official e7bddb9a7eecdcf81f36da9fa38bd9d4d3f155c2；其 RamBlock gitlink 为 00a6e5dd6bb1709e817e13daec7986308cfb6d0f，而 unixnu-fork gitlink 为 737f6dae119ef11990e77dc06bcead945098865e，不能混用。官方工作树另有 DarwinBoot dirty 和未跟踪 OS profile，不能把工作树整体称 clean。

[builder](<../../UniXNU-official/scripts/build-sheng-source-storage.py#L184-L268>)从独立 C/C++ recipe 逐 source 编译，分别写 command/log，check_object 后 ar，report 明确 runtime_qualified=False；脚本存在不等于已执行。已搜索 Windows build 中 archive/map/report/kernel.macho/BootLog.o/symbol receipts，以及官方 build（目录不存在），没有发现当前目标成功回执；搜索不覆盖全部 WSL，也不证明世界上没有产物。历史 CI archive 日志只打印路径；kernel-bootstrap.log:9177,9179 与 reference-lto 日志:5379,5381 有 unresolved native_source_storage_start。旧失败 recipe 及其 partial MJ 保留，未重跑；参见 [旧记录](<D:/yizhishouji/work/gpu-xnu-target-recipe-r1/README.md>)。历史 r61/r62 hook、二进制字符串和正常卸载/重启证据仍有效于其历史范围，不转移为当前目标证明。

[OSPtr](<../../UniXNU-official/out/feeds/xnu-3199e8bc/libkern/libkern/c++/OSPtr.h#L38-L110>)由 TU opt-in 宏决定 raw/shared；定点搜索 feed 头没有 define/undef，但有 43 个实际 C/C++ TU 自己 define。故 builder 参数或失败 IOPlatformExpert recipe 无宏，仍不能证明 RamBlock TU 模式。需要实际解析后的目标 recipe、头路径及 TU 预处理证据，当前无授权构建，不执行求证。

## xigua 固定公开依赖与历史来源

固定 [startup](<https://github.com/breezeczz/unixnu-xigua/blob/23774fc3064a865082e716ae0221832505607b1f/kernel/gpu/XiguaGpuStartup27.cpp#L11-L19>)及 [worker](<https://github.com/breezeczz/unixnu-xigua/blob/23774fc3064a865082e716ae0221832505607b1f/kernel/gpu/XiguaGpuStartup27.cpp#L84-L113>)可见 phase/coprocessor include、extern、调用及失败保留资源策略。完整 [tree API](<https://api.github.com/repos/breezeczz/unixnu-xigua/git/trees/23774fc3064a865082e716ae0221832505607b1f?recursive=1>)为 tree 485945f1931920e3948c1aa0effd5c5e36eeb326，152 entries/131 blobs/0 gitlinks，truncated=false。

定点读取该树 121 个代码/patch blobs，共 1,664,551 bytes，精确 XiguaRuntimePhases27 / xigua27_runtime_phase_ / xigua27_coprocessor_ 仅五文件：AudioPcm.cpp、XiguaGpuStartup27.cpp、AdspProbe.cpp、Recovery.c、AudioPlayback27.cpp；只有 include/extern/call，没有匹配定义。Recovery 额外 runtime_arm/monitor/resources/stop 也没有定义。GpuPowerProbe.cpp 定义 upstream startup wrapper，不是 phase 实现。

历史 [598acbf 索引](<https://github.com/breezeczz/unixnu-xigua/blob/598acbf65f9ce70f9aaaac4d66a5fa55ce47299b/mainline.json#L208-L210>)列 RuntimePhases27.c SHA256 2aea749abbb10decc16a0707aaa32ca19079d6392628a72f182fdbc64f59b4a7、头 16f3cf3dc70ee08bce47f8ebea649fa2cf51036b618253d12b1652e8ce2cd91f；L349 列私有 archive builder 8e268be3946bd2cb2167c0b4eee2fc1cb95d2e30b6731129dff8cee178a5ba86。这是历史外部输入标识，不是源码内容或当前固定版本实现证明。旧 [README:15](<https://github.com/breezeczz/unixnu-xigua/blob/598acbf65f9ce70f9aaaac4d66a5fa55ce47299b/README.md#L15>)及当前 [README:82](<https://github.com/breezeczz/unixnu-xigua/blob/23774fc3064a865082e716ae0221832505607b1f/README.md#L82>)说明完整重建仍依赖外部私有树、工具链和其余材料。路径历史 [] 不会跟随移位，也不是从未存在证明。

结论只限公开实现闭包未闭合，不评价未知私有锁/drain/deadline 行为；只借观测到的顺序与失败保留策略。SM8550/16KiB/example 板与 houji SM8650/4KiB、APFS绑定/FUA/window 前提不同。未复制源码，其他指定作者全覆盖仍未完成。

## UUID、selectVolumeSeed 与 token

[设备 SourceRootBinding](<../package/SourceRootBinding.cpp#L81-L121>)实现 native_verified_block_volume_device，不是 selectVolumeSeed；其 UUID/name/major/minor 为 borrowed getProperty，另调 root authorization，不能当 seed selector 已修证据。官方 [RamBlock selector](<../../UniXNU-official/drivers/RamBlock/NativeRamBlock.cpp#L632-L685>)同样借用属性、裸 getProvider 遍历，且 attachStore 有副作用。工作区 [诊断草稿](<D:/yizhishouji/work/gpu-token-ack-r1/RamBlock/NativeRamBlock.cpp#L668-L784>)虽对 query 使用逐级 copyParentEntry，seed selector 仍裸链；最终 retain 不保护此前 detach 窗口。

XNU [copyProperty](<../../UniXNU-official/out/feeds/xnu-3199e8bc/iokit/Kernel/IORegistryEntry.cpp#L479-L491>)在属性锁内 retain；[copyParentEntry](<../../UniXNU-official/out/feeds/xnu-3199e8bc/iokit/Kernel/IORegistryEntry.cpp#L1800-L1828>)在 registry 锁内 retain，而 getParentEntry 释放后返回。这保护对象生存，不提供 UUID 不变、拓扑原子快照或 service active 保证；目标 OSPtr 模式未核，未改代码。

[RootCommands](<../drivers/ShengUfs/RootCommands.h#L353-L438>)在 admit 成功后 enter失败、hostLock失败、validate/poison/window失败等早退缺 operation release，正常尾部才退出 lease 再 release；清理返回值被忽略。panic hostLock失败仍 fail-closed，不撤销旧纠错。[adapter](<../drivers/ShengUfs/freeze_adapter.cpp#L29-L37>)reconcile不退休token，host_exit只退出lease，release要求正常上下文且无lease。GF_CONTEXT必须持久保留凭据，不能无条件release。

历史 [r3 host候选](<D:/yizhishouji/work/gpu-ram-retirement-r3/run-9w6cbkho/retirement.h#L21-L71>)已实现8条预分配记录、admit前reserve、失败原子排队、normal有限扫描、先host_exit成功再release成功才Free，以及独立动态引用。既有 [status](<D:/yizhishouji/work/gpu-ram-retirement-r3/run-9w6cbkho/status.json>) PASS、[test](<D:/yizhishouji/work/gpu-ram-retirement-r3/run-9w6cbkho/test.log#L1-L42>)41场景；binary SHA256 e84ff82d7182a8edc2a2de2ec72654cceed62bd0f49e18a153dc212bf57a76fd。本轮仅复读，没有重跑。它不是生产实现：schedulerQuiesced=false、canFree恒false，无生产registry/acquire/ABA、实际scheduler/stop/free、完整direct entry、目标ABI/DMA/PAC/实机资格；不能把容量8直接扩成64就宣称完备。应复用其所有权策略和测试，而非重造同一候选。

## 待办复核与收尾

- 本轮定点源码/旧证据核查完成；当前目标成功编译/成员符号、OSPtr TU模式仍未确认。
- UUID持有引用/拓扑语义及生产延期清理仍未修；后续先设计最小适配与生产生命周期前提，不自行运行host/target测试。
- W8全writer admission-close/drain/private flush/物理DMA退休、W9 authorized consumer、GPU-A硬件验收均未完成；enabled=0。
- 保护快照 [before](<D:/yizhishouji/work/gpu-source-closure-r4/before.json>)记录12项原dirty状态/19文件字节hash和lock；提交仅本报告+porting，外层交接单独更新。提交/推送校验结果见 [最新交接](<D:/yizhishouji/交接文档_最新.md>)。
- 本轮完成即停，等用户继续；不构建/下载compiler/打包/CI/手机/GPU，不删PAC、不用foreign SDK、不碰保护集/gitlink/lock。总移植未完成。
