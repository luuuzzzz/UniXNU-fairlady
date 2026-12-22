# v63：IOKit `/chosen` 属性路径遥测（display-scale 请求未落入 bin_buf/plain 处理器）

日期：2026-12-22（Asia/Shanghai）
基线：v62（ADT 已含 `/chosen/display-scale=3`、`/chosen/display-rotation=0`、`/product/artwork-scale-factor=3`），但 SpringBoard/contextstored 仍以 `FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: ... (1125x2436/0) 60Hz sRGB SDR>` 断言退出。

## 1. 假设与修改
- 假设：v62 ADT 属性已存在，但用户态 MobileGestalt 的 `screen-parameters` getter 通过 `IORegistryEntryFromPath` + `IORegistryEntryCreateCFProperty` 读取 `/chosen/display-scale` 时失败，导致 `preferredScale=0`；需要用内核 IOKit 遥测区分是路径解析、属性请求、MACF、序列化还是缓存问题。
- 修改（patch 0025，commit `ab0b937`，随后 `750e416` 扩展 plain 路径）：
  - 在 `IOUserClient.cpp` 的 `is_io_registry_entry_from_path` 统计 path 解析/入口/回退；
  - 在 `is_io_registry_entry_get_property_bin_buf` 与 `is_io_registry_entry_get_property` 统计所有返回路径上的属性总数、`display-scale`/`display-rotation` 精确匹配命中、MACF 结果、返回码与序列化失败次数，并记录最后属性名；
  - 在 `kern_exec.c` 增加 `fairlady_v63_kernel_probe` 直接核对 `/chosen/display-scale` 存在性，V61BRK note 追加 `V63 pT/pM/... qT/qM/... uT/uM/... kO/kP/kD/kL/kV`；
  - `FairladyV63State` 仅统计，不改变 IOKit/LAUNCHD/MACF 任何返回语义。
- 约束遵守：不修改厂商 PE32，不改 `kernel.json`/`payload.json` 资格，不绕过门禁，不重写 GPT/UFS；单轮 RAM-only 实机。

## 2. 构建与静态核对
- CI：首次 run `50996906045` 失败（0025 对 annibale `regtrace_report` 上下文不匹配），`50999707071` 主动取消（旧补丁），最终 run `51000779869` success，artifact `fairlady-xnu-90`（id `17523577179`，235,913,773 B）。
- kernel：`v63/kernel-v63.macho` 138,783,888 B SHA-256 `5cb6c975692561f7aa6684774bd89cfba0c3eb4523b26733cc8c55f933397193`。
- payload：`v63/Mu-fairlady-payload-v63.img` 167,772,160 B SHA-256 `4e2b0f3e2b419827aaa97b04520c4e331bca3d48b123c4e3a6d666a8c17b13dd`；`verify-v63.log` 返回 `"verified": true`；ADT SHA-256 `bf95749c...8255`（同 v62）。
- 固件：`v63/Mu-fairlady-v63.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- 本地门禁：TOML/YAML 解析、`validate_fairlady_config.py`、`test-adt.py`、`test-upstream.py` 通过（本轮复核）。
- 静态反汇编：
  - `fairlady_v63_is_display_prop` 先比较 `display-scale`（13 字节 + NUL），否则比较 `display-rotation`（16 字节 + NUL）；`display-rotation` 字面量被编译器优化为立即数比较，属正常现象，匹配器无误。
  - `fairlady_v63_trace_prop` 先自增 `prop_total`，再调用 matcher 后自增 `prop_match`；若 display-scale 到达该函数，`qM` 必然 ≥2。
  - MobileGestalt `screen-parameters` getter `0x1b22ba89c` 先以 `display-scale` 调用 `0x1b22abebc`（内部 `IORegistryCreateCFProperty`），再以 `display-rotation` 调用同一 helper；`main-screen-scale` 读取返回 CFData 偏移 0xc 的 float。
  - `SearchCFProperty 0x197ebabf0` 的两个 key 的 CFString 类型/编码一致，均走同一 `IONotify`/`IOConnect` stub（`bin_buf` msgh_id 0xb49 / plain 0xaf5）。

## 3. 实机结果（v63，单轮 RAM-only）
- payload 160 MiB，`verify-v38-final-payload.py` 返回 `"verified": true`；Windows `run-v63.ps1` 一轮完成，`fastboot boot` 成功、`fairlady-uefi seen after 27.3s`、`fastboot stage` exit=0、`fastboot oem ramdisk` exit=0。
- 采集 120 s：94 份 live log（最终 `v63_live_log_094_118p8s.txt`）+ 8 张 BMP（已转 JPG 目视），`elapsed=117.726s`、`panic=0`、`heartbeat=48188`、`stage=662`、`stage_count=1598`、`fault=15529`、`substage=1`、`stage_label=S6.30 EX 333 0 fairplayd.H2`。
- 崩溃现场：首个 SpringBoard pid 28（0x1c）在 +5.593s 崩溃；后续 SpringBoard 多轮重启（pid 103/7c/a9/bb/d4/eb/fc/103/10f/119/120/129/133/144）与 contextstored 等进程均在同一 PC `0x1bcdd2d60` 崩溃，全部为 `FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: ...; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>`。
- 遥测（首个 SpringBoard）：`pT=66 pM=33 pB=0 p0=0 pF=0 pE=33 pO=0 ... qT=237 qM=1 qX=0 q0=0 qD=1 qN=0 qS=0 qL=4 qV=0 qE=0 qP=display-rotation uT=0 ... kO=1 kP=1 kD=1 kL=4 kV=3`。
- 最终 pid 0x144：`pT=1070 pM=401 ... qT=1416 qM=1 ... qP=display-rotation`。跨全部进程 `qM` 始终为 1、`qP` 始终 `display-rotation`；`qT/pT/pM` 随系统运行继续增长，`uT=0`（plain 路径从未进入）。
- 内核探针 `kO=1 kP=1 kD=1 kL=4 kV=3`：直接读取 `/chosen/display-scale` 成功，值 3。说明属性数据与 ADT 写入正确。
- 屏幕：8 张截屏首末目视均为黑底苹果标 + 白色进度条，底部 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`，非锁屏/SpringBoard，触控未验证。

## 4. 结论与下一步
- 结论：
  1. `/chosen/display-scale` 在内核中真实存在且可读；`IORegistryEntryFromPath` 每次都成功拿到 entry（`p0=0 pF=0 pE=33`）。
  2. `display-rotation` 的 bin_buf 查询成功 1 次；`display-scale` 的请求从未到达 `trace_prop`（`qM=1 qP=display-rotation`），且 plain 路径 `uT=0` 从未被调用。
  3. 已知唯一未埋点的内核出口是 bin_buf/plain handler 开头 `CHECK(IORegistryEntry, registry_entry, entry)` 直接返回 `kIOReturnBadArgument`；其余 return 路径均已覆盖。
  4. 由于 `screen-parameters` getter 在一次执行中先读 scale 后读 rotation，当前 `qM=1` + `qP=display-rotation` 与「scale 的 CreateCFProperty 请求失败/未发出，rotation 成功」一致；同时首轮生成的 scale=0 结果可能被 MobileGestalt 缓存固化，后续进程不再调用 getter。
- 阻塞点：仍需区分 scale 请求是在用户态 SearchCFProperty 前失败，还是在 MIG 服务端 `CHECK` 处被拒绝（或首轮缓存固化）；当前证据不足以直接把 ADT 或 getter 判为修复完成。未进入真实锁屏/桌面。
- 下一步 v64：在 bin_buf/plain MIG handler 的 `CHECK` 之前增加入口计数与 `property_name`/`registry_entry` 原始值记录，区分「请求未到达内核」与「CHECK 失败」；同时核对 MobileGestalt 缓存途径（RAM Data 下 `com.apple.MobileGestalt.plist`）以免首轮失败被固化。继续单轮 RAM-only 验证。

## 5. 归档
- 原始证据：`v63/evidence-v63/raw/v63/`（106 个原始文件 + 8 张转换 JPG，共 114 个文件）
- `v63/evidence-v63/runtime_result.json`（13,136 B，SHA-256 `570c7203bd21226d1e630b1bb2b15f558273c75fec31e60b89809292c95e5062`）
- `v63/evidence-v63/v63-runtime-manifest.csv`（14,118 B，115 行，SHA-256 `f0d9eec0c70a7984b2697c3f634478ee0dd259a0d8b397fe3cd65020652373fd`）
- `v63/evidence-v63/v63-evidence-runtime.zip`（736,033 B，SHA-256 `3eddba4d3f7fb7b229c8f655c5517f503d98af435459e042adb886bfd9afb3b4`）
- `v63/evidence-v63/v63-raw-evidence.zip`（726,012 B，SHA-256 `ce8cc89b73635763833ec66fee3cad32e837f6516d625bad966f17d2e16ba9d0`）