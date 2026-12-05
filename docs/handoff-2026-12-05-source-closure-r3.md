# GPU-A 前置源码闭包复核 r3（2026-12-05）

## 三问

1. 确认：当前设备源码有 archive force-load、bsd_init 启动、SourceStorage→BootLog tick→可选 PE hook 的完整声明调用链；历史 r62 已记录正常重启观测，不能写成从未验证。外部 xigua 代码还有真实 startup owner/phase、panic 尝试加锁与失败保留策略可借，但不是 houji W8/W9。
2. 依据：设备基线 `c8a08c41b5b89aa07c3c83f0908ee5ad59263fc1`；下列固定文件行号、hash、历史记录和 cache 边界。仅源码/旧记录复核；未重新播放历史录像、未编译、未派 CI、未碰手机。
3. 纠错：r2 的“目标执行未证”应限定当前待验构建，不能抹去 r62 历史记录；archive 日志打印路径不是成员/最终符号证明；外部被调用的 phase API 不能只凭调用点当作已审查实现。

## 本地声明链与真实产物边界

- [board:29–48](<../board.toml#L29-L48>)先 component:ShengUfs，再显式 source-storage policy builder，后 fileset reference。
- [defconfig](<../configs/houji_ios27_defconfig#L9-L11>)包含 `-Wl,-force_load,{tree}/build/sheng-source-storage/libShengSourceStorage.a` 和 CONFIG_XNU_SOURCE_STORAGE。
- [runtime patch](<../patches/xnu-12377/source-storage-runtime.patch#L1-L10>)在 bsd_init/vfsinit 后 weak-import/call native_source_storage_start；这是补丁内容，不是当前目标已应用的二进制证明。
- [SourceStorage:83–133](<../package/SourceStorage.cpp#L83-L133>)检查 native-source-storage/attempted，加载 storage/APFS、注册 constructors、启动 UFS/Data，然后 tick(0)；sheng-log gate 另控制 check thread。
- [BootLog:2206–2249](<../package/BootLog.c#L2206-L2249>)一次性 tick 在日志 gate 前安装 PE hook；只在允许且无先存 hook 时安装。日志 writer 启动和正常 reset 路径存在，仍缺所有 writer 统一最终屏障与物理 DMA 退休。

本地 cache `D:/yizhishouji/build/ci-46091858666/logs/` 的 archive-09-build-sheng-source-storage.log 与 component-ShengUfs 日志只打印 archive 路径；不是对象清单或 link receipt。该轮 kernel/prelink 日志有产物，prelink 还记 unresolved closure refs=21、runtime qualification pending。该历史构建不能替代当前 GPU 草稿的最终链接/运行证据。

### 本地 package caller 与单独 TU

[board:56–60](<../board.toml#L56-L60>)设 unixnu='../UniXNU-official'；[package入口](<../scripts/package.sh#L8-L17>)读取该root并exec其release。因此 rponeawa workflow82b 只是参考，不能当 houji 当前打包器。

实际本地主树 `src/UniXNU-official/scripts/build-sheng-source-storage.py:204–253` 和对照 `src/unixnu-fork/scripts/build-sheng-source-storage.py:202–245` 按source分别编译 stem.o，再 ar rcs；BootLog.c→BootLog.o，SourceStorage.cpp→SourceStorage.o，**不是聚合为同一TU**。这仍只是recipe，不是本轮已执行成功。

设备 `.github/workflows/package.yml:34–43,70,78–81` 仍有 upstream checkout/UEFI REPLACE和out/example模板项，不能据此认定当前houji历史CI实际pin。BootLog注释所说monitor不是本目标调用证据；本地明确 caller 是 SourceStorage.cpp:128一次tick，别板BootProgress.c的每秒monitor调用不能移植归因。

## 必须保留的历史证据

[porting:114–117](<../porting.toml#L114-L117>)记录 r61 引入 hook（提交 ca2b510）、二进制字符串断言；r62 镜像 SHA256 `12c4fbf75b362ea6c6f7ab6b15ae3629c4bb708897b25af87aa3880d6eea526b`，记录的录像 t≈258 条消失、t≈265 MI logo，无旧30秒 timeout panic，读回有卸载序列。

本轮确认的是这份历史记录存在且与接入源码相互对应，不是新做设备验收；复位外观本身也不能单独唯一归因某一 SMC 路径。正常复位/卸载观测不证明所有 UFS/GPU/SMMU DMA 退休，不给 GPU 上电授权。r2 报告保留作历史，以上限定覆盖其过宽“执行未证”表述。

## 指定作者实际源码：breezeczz 补读

固定 `breezeczz/unixnu-xigua@23774fc3064a865082e716ae0221832505607b1f`：

- [GPU startup](<D:/yizhishouji/work/gpu-extra-sources-r1/sources/breezeczz/unixnu-xigua/kernel/gpu/XiguaGpuStartup27.cpp#L33-L129>)检查 root/cache/data ready 和 shutdown；phase begin→coprocessor owner→upstream startup→init complete及published service→metadata handoff→owner/phase end；失败保留 owner/resources 到 reset，single-start boot-arg gate。SHA256 `8fa6db5f1218380a533b49212759ebff5932ee91d324cb1cacb80e9221038d5e`，git blob `a4324cde05c556e2ab1803e5c252658750f949bf`。
- [UFS panic sink](<D:/yizhishouji/work/gpu-extra-sources-r1/sources/breezeczz/unixnu-xigua/kernel/ufs/XiguaHfsUfsV3.cpp#L605-L673>)检查授权binding/nonce/receipts，单次 CAS 后尝试取得 API/host 两锁，失败即返回；取得锁后保留到必需reset，不是普通可恢复freeze。固定payload、queue idle/SMMU状态检查后单块FUA写。SHA256 `43662a45adb54069b6e90022211891ab3cae58bddeeb0b0cb7d618118a138941`，blob `985f511eab807e65383b6cb0b43a1853d2419750`。
- 适用前提：xigua板级 root绑定、专用窗口、固件/SCM owner、队列所有权、固定计数频率和实际FUA契约；文件名/接口还有HFS路线，不改变本项目 APFS+官方 iOS 路线。只借策略，未复制实现，未证明任何本机硬件资格。
- 重要缺口：startup include 的 `XiguaRuntimePhases27.h` 及所调用 phase/coprocessor 实现未在该固定完整 tree 中找到同名/对应路径（缓存 tree及远端recursive API均 truncated=false）。这只限定该树路径覆盖，不能推断外部生成文件/其他仓库不存在，不能声称 phase 的闭锁/排空已核实。之前精选缓存不是完整驱动审查的纠错同样适用这里。

复核命令：Get-FileHash 对上述两文件得到上列hash；读取固定commit/tree JSON，远端 `gh api repos/breezeczz/unixnu-xigua/git/trees/23774fc3064a865082e716ae0221832505607b1f?recursive=1` 后 PowerShell过滤runtime/phase/coprocess路径无输出，truncated=false。首个 --jq 正则引号被PowerShell吃掉导致 function not defined: Runtime/0，已改为JSON反序列化过滤；失败不是仓库缺失证据。

## OSPtr 与旧失败recipe

[OSPtr.h:69–107](<D:/yizhishouji/src/UniXNU-official/out/feeds/xnu-3199e8bc/libkern/libkern/c++/OSPtr.h#L69-L107>)按 IOKIT_ENABLE_SHARED_PTR 选择 OSSharedPtr 或 raw pointer。只搜索旧 recipe JSON 没有该宏不能证明整个 TU 无宏；include也可定义。

[旧recipe记录](<D:/yizhishouji/work/gpu-xnu-target-recipe-r1/README.md#L5-L13>)明确 IOPlatformExpert 编译失败，partial MJ JSON 不是成功对象/recipe；没有执行 RamBlock builder。故本轮不能用其不存在宏或partial产物解决当前 diagnostic query OSPtr ABI 问题。保持未确认，不运行编译求证。

## 主树基线与 recipe hash

实际入口指定的是 `src/UniXNU-official` 仓，HEAD `e7bddb9a7eecdcf81f36da9fa38bd9d4d3f155c2`，不是 `src/unixnu-fork` 的 `a6f6b967a3617f882448ec384d5727bb4f77c341`。官方主树脚本 SHA256 `CE05D3789FC45CD66E649AD86E0A8A522DDBE23A126C644DF68E8E8B6A10B80C`；当前设备 BootLog=`77CB97443C75B4A271A4F95BA7B57BD5630DC967B8D18644710161AE9408610A`，SourceStorage=`E94BE3C17736D4ED89A55DEE71A618DFA02A9A73CC0B5FFCC4D15C18E2566551`。

[主树recipe 204–245](<D:/yizhishouji/src/UniXNU-official/scripts/build-sheng-source-storage.py#L204-L245>)明确 source list 后逐文件 `compile_command` 输出 `stem.o`、check_object、收集 objects；[257–269](<D:/yizhishouji/src/UniXNU-official/scripts/build-sheng-source-storage.py#L257-L269>)再 ar rcs。故 BootLog/SourceStorage 是**独立TU**，并非合并TU。目标潜在 precedence（device/package，再 kits/sheng，再 tree）见[98–103](<D:/yizhishouji/src/UniXNU-official/scripts/build-sheng-source-storage.py#L98-L103>)；本次具体调度输入尚无对象清单/compile receipt，不把潜在路径优先级冒充当前实际编译源。

## 指定作者范围说明

本轮实际补读 breezeczz 固定repo的 startup/UFS panic 源（每文件sha256及git blob见上）；xigua board固定SM8550 `a9f45dc60c035084b95463781538380f4c3606c9`、16KiB iOS27 bringup、example=true、无 UFS component（board.toml:4–24、feeds.toml:1–5），与 houji 4KiB SM8650 不同。此前r1/r2固定作者报告覆盖其余指定账号的选读实例和边界，但不是各人仓库/驱动全覆盖；本轮不扩大成“所有实现已审完”。当前c8a08c4有12项保护脏集；本轮只将porting新增一条finding及一条next_action，并增加本报告与外层交接，不纳入其余脏文件。

## 收尾与后续

保持 GPU planned、enabled=0。UUID borrowed property、selectVolumeSeed、token早退延期所有权未修；W8 admission/drain/private flush/DMA receipts 与 W9 consumer 均未完成。其他指定作者完整覆盖仍待做，不以本轮一个作者补读冒充全覆盖。

下次用户继续：先补实际当前脚本版本/最终成员与符号历史证据、外部phase实现来源；不重造已有局部stop/flush。无额外授权不构建/CI/设备。本轮只提交本报告与porting记录，保留12项原脏集，最新交接另更新。
