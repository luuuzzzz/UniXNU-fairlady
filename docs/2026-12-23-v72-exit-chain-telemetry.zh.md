# v72：退出链遥测最小修复、云 Mac 本地构建、payload 校验与唯一一次 RAM-only 实机（2026-12-23）

## 1. 当前阶段与结论（阶段 A）

- **阶段 A（RunningBoard / SpringBoard / backboardd 退出链）**。v72 已完成云 Mac 本地构建、全门禁与 payload 校验，并执行了**唯一一次** RAM-only 实机（120s 观察 + 自动 `oem reboot` 回 Flyme/ADB）。
- **实测退出链（直接来自 92 份 live-log 的持久 exit journal，panic=0）**：
  1. **backboardd 62/218/259 三次都是自行向自己发送 SIGABRT**：`|SG Tbackboardd <pid> Cbackboardd <pid> sg6 ns2 c6 f0 sp<pid> sn=backboardd pc24c8a81d0 lr1fc82d7dc`，随后 `|EX backboardd <pid> rv6 xh0 ns2 c6 f0 sp<pid> sn=backboardd`。caller=target=sender=backboardd 自身，属普通 `abort()`/raise 路径，**不是** `OS_REASON_GUARD(ns23)`；三次 2048B stderr 槽均为空。对应 stage EX 时间 +25.739s（pid62，SP +4.106s，前 1.3s 有 `WIC backbo62 f40000083 e0 k0` +5.432s）、+33.622s（pid218，SP +28.966s，WIC +29.764s）、+41.773s（pid259，SP +39.711s，WIC +39.914s）。
  2. **谁杀 SpringBoard 27/260 已证明**：是 **runningboardd（pid 27，RunningBoard）** 以 SIGKILL + `OS_REASON_RUNNINGBOARD(ns15) c0 f5` 下一次杀 SpringBoard 28（stage EX +29.685s）与 SpringBoard 236（stage EX +39.999s）。`|TM TSpringBoard <pid> Crunningboardd 27 sg9 ns15 c0 f5 sd=<RBSTerminateContext| explanation:/usr/libexec/backboardd respawn reportType:None maxTerminationResistance:Interactive> pc24c8b0efc lr28682bd9c`；`|EX` 带同样 `sd`。显式 assertion/explanation 为 **`/usr/libexec/backboardd respawn`**，reportType=None，maxTerminationResistance=Interactive。SpringBoard 28 的 603B stderr tail 含 `SBCoverSheetPrimarySlidingViewController` 过渡不平衡与 `longPressBehavior: 0 previousValue: 0`；SpringBoard 236 stderr 槽为空。
  3. **runningboardd 的 SIGTERM 来自 launchd 1**：约 43s（首次在 `elapsed=43.335s` 的 log_034 出现），launchd(1) 向 SpringBoard 265 与 runningboardd 27 发 `SIGTERM(sg15 ns2 cf f0)`：`|SG TSpringBoard 265 Claunchd 1 ... pc24c8a3404 lr24c8b659c`、`|SG Trunningboardd 27 Claunchd 1 ...` 及对应 `|EX ... rvf xh0 ns2 cf f0 sp1 sn=launchd`。SpringBoard 265 于 +40.171s spawn，存活不到约 3.2s；此后无新 runningboardd/SpringBoard。
  4. **系统面级联退出**：约 +42.985s 起大量进程 `|EX`；launchd 1 同时以 `pc24c8a21b8 lr10004bd54` 向 ReportCrash 124、chronod 103 发 `sg9 ns2 c9 f0`（SIGKILL），stage EX 分别 +45.840s/+45.883s；随后所有进程退场，日志记录到 118.99s 仍 `panic=0`。
  5. **launchd 为何进入 shutdown/teardown 尚无直接证据**：时间上紧接第三次 backboardd self-SIGABRT（+41.773s），可能为连续 backboardd 崩溃/respawn 失败触发 launchd/watchdog 级联，但日志中没有 shutdown 原因字符串/watchdog 触发记录，**不写成定论**。
- **v71 的 SpringBoard 286 正常退出 255 在 v72 未复现**：92 份日志中 0 条 `|EXS`、0 条 `|AB`、0 条 `rvffffff00`；exit255 的 syscall PC/LR 仍未证明。
- **屏幕**：仍未进入锁屏/桌面，触控未验证。2.0s 为 `FAIRLADY XNU V31` 早期诊断占位屏 + Apple logo + 底部统计条；17.0s 黑底白 Apple logo + 底部条；32.5s Apple logo 消失，仅中心 spinner + 底部条；**48.0s 之后排除底部 130px 的主区逐像素完全不变（48→63.5、63.5→79、79→95s changed_px=0，仅底部条有 472/428/432 px 变化）；95.0s 与 110.0s BMP 完全一致（SHA `ecbd49971a72e7b1…`）**。无锁屏文字、壁纸、桌面图标、电池/home indicator/info chrome。

## 2. 静态反汇编 / 退出链预期与实测的关系

- **XNU 内核内终止路径（静态）**：`terminate_with_payload_internal`（`bsd/kern/kern_sig.c`）通过 `build_userspace_exit_reason` 生成 kcdata `EXIT_REASON_USER_DESC(0x1002)`/`EXIT_REASON_USER_PAYLOAD(0x1003)`；`psignal_internal` 的 `build_signal_reason` kcdata 含 `KCDATA_TYPE_PID(0x36)`/`PROCNAME(0x37)` 可还原 sender；`abort_with_payload_internal`（`kern_exit.c`）以 SIGABRT 投递用户命名空间 reason；`exit()` 可在 `exit1` 前抓 exit syscall PC/LR。v72 的 `|TM`/`|AB`/`|SG`/`|EXS` 即对应这些分支。
- **用户态静态核查（v71 已提取 `/tmp/v72bin/{SpringBoard,runningboardd,backboardd,launchd}`）**：RunningBoard 含 `_terminate_with_reason` 导入及 assertion 超时/owner exit/launchd spawn 日志字符串；backboardd 有 `_abort_with_reason`（`__auth_stubs` 调用点 `0x10002f570`，`you may not link <%s> into backboardd`，对应 `OS_REASON_GUARD=23` ns23 路径）、`___assert_rtn` 调用点 `0x1000071a8`（`BKHIDDirectTouchEventProcessor.mm` displayInfo displayUUID）、`0x10000f3cc` / `0x100013aa4`（`BKDirectTouchState.mm` pathCollectionEvent/行 0x98f/0x875）以及 `_os_log_fault_impl`；libsystem `abort_with_reason` 走 `__abort_with_payload`+`brk #1`，`abort()` 走 raise SIGABRT。
- **v72 实测回答**：
  - `|TM`/`|SG` 成功还原 sender/assertion：RunningBoard pid27 以 ns15 c0 f5 SIGKILL SpringBoard 28/236，explanation 为 `/usr/libexec/backboardd respawn`（**不是** RunningBoard 自发的 assertion 超时）；runningboardd 27 自身被 **launchd 1** SIGTERM（**不是** RunningBoard 或内核 watchdogd）。
  - `|AB` 未命中、`|EX` reason namespace=2：backboardd 三次走普通 SIGABRT（ns2 c6 f0）而非 `OS_REASON_GUARD(ns23)` 的 `abort_with_reason`。abort 调用现场 PC `0x24c8a81d0` / LR `0x1fc82d7dc` 已记录，**尚未做符号化/反汇编映射**。
  - 2048B stderr 环工作正常（SpringBoard 28 捕到 603B），但 **backboardd 三次 abort 前没有任何 stderr 写入**，因此 abort 文本/ObjC exception 未从此路径获得。
  - `|EXS` 未命中：v72 无 SpringBoard 正常 exit255，v71 的 286 退出原因仍只能靠 v73 复现（若再出现）。

## 3. 修改文件与门禁（VM 真源）

- `xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch`：575 行，18,891 B，SHA-256 `7d25278776fcaf8998651c5353d2bd6b00f404899a78c621fc363a8bd47fdd75`。修改 `bsd/kern/kern_exec.c`（`FAIRLADY_V72_SLOTS 8`、`MSG 2048`、`CHUNK 512`、`LINE 896`、滚动 stderr、journal 旋转、reason 解析、`TM/AB/SG/EXS`、`EX` 扩展）、`bsd/kern/kern_exit.c`、`bsd/kern/kern_sig.c`、`osfmk/arm64/status.c`（`fairlady_v72_user_lr(thread_t)`）。
- `tools/build-fairlady-xnu12377.sh`：SHA-256 `f3d91a7967ef47b945253702e1bb47d5c444c7eab3b79de4183d869e2c4d7623`；增加 0034 apply/source marker 门禁，并将 v59 gate 从单 iovec 更新为检查多 iovec 循环（仍 fail-closed，非弱化）。
- 未改厂商 PE32、未手改 `kernel.json`/`payload.json` 资格、未 push origin、未触发 GitHub Actions；`.github/workflows/xnu.yml` 未改。

## 4. 构建环境、产物与 SHA-256

| 项 | 结果 |
| --- | --- |
| 构建环境 | 云 Mac `fairlady-m4`（Tailscale `chuzu@100.86.50.50`，M4 16GB，macOS 27.2.1 Build 26B131，Xcode 27.2，完整 iPhoneOS27.2 SDK，Homebrew `/opt/homebrew`）；本地构建，未触发 GitHub Actions |
| 构建/门禁 | 云 Mac 本地 `tools/build-fairlady-xnu12377.sh` 真实编译成功（`build4.log` 无 error/BLOCKED；此前失败记录保留）；`verify-payload` 通过；`panic-entry` PASS（补齐 `DiagFont.h` 后） |
| kernel | `v72/kernel-v72.macho` **139,156,776 B**，SHA-256 `f94a893082d80308d4b8cb5a744d0eeb1c57bbfd4cc547bf81df69b7289af438` |
| kernel.json | `v72/kernel-v72.json` 15,317 B，SHA-256 `a02203e5c3f3ce3315642cebd2d69b3cdf15f9e82d0db7a6b84af6c4c4865773`；原样生成：`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`、`images_modified=false`、`source_inputs_modified=false` |
| payload | `v72/Mu-fairlady-payload-v72.img` **167,772,160 B（160 MiB）**，SHA-256 `d4e67d021d261192c477dddcb75e8d787aec10e56bfe7d0c7943853b5a175701`；`v72/payload-v72.json` 2,115 B SHA-256 `cc25345d8a3628a094d3ffeb2543a41ddf842531837a8c901bd7bff21722f9e0`；`v72/verify-v72.log` 1,438 B SHA-256 `bf361db7e055ca29a1a0f47cab0515480fb38ccfdb260732b36ef98cc52de550`，`verified: true`；`content_bytes=140,469,339` |
| payload 组成 | kernel 139,156,776 B；ADT 16,644 B SHA-256 `6dfcc94783b0d4a8048904484766bc37baccd3f9e83dd85e335124f926942bc2`（`make-fairlady-adt.py` 每次新 64B random-seed 生成，故与 v71 不同；root-matching XML SHA-256 `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`）；trustcache 89,080 B SHA-256 `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`（与 v71 相同）；ramdisk 1,085,568 B SHA-256 `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed）；`unixnu.toml` SHA-256 `3822814301049ad3453a08fe82218706695c9e8989aa7e29b10bf94e6b43e171`；kernel args 沿用 v71：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460` |
| 固件与脚本 | `v72/Mu-fairlady-v72.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v71/v70 字节一致，仅文件名换为 v72）；`v72/run-v72.ps1` 11,886 B SHA-256 `d612715c4fbf819e0f637fabce4a96838f9c273b615a6f4bddc3d9a6b6408f97`（payload guard `d4e67d02…5701`，firmware guard `2de26c5d…0f13d0`）；实机前脚本与日志均复核 payload/firmware SHA |
| 静态核对 | `v72/static-checks.log` SHA-256 `65f6c072e8f96192425c0845a211bea0fdf1fd417d99a1e018c7b1fe8e3af506`：`strings` 命中 `T%s %d C%s %d sg%d`×1、` pc%llx lr%llx`×2、`|EXS %s %d st%d pc%llx lr%llx`×1、`|EX %s %d rv%x xh%x ns%u c%llx f%llx`×1、`fairlady_v59_trace_write`×1、`fairlady_v71_msgs`×1、`W%x.%d.%u %s`×1；`kernel-v72.json` 资格原样通过；`verify-v72.log` verified true；`panic-entry= PASS` |
| 传输 | 云 Mac→VM 通过临时草稿 release `494687929`（tag `v72-transfer-tmp`）上传 `v72-artifacts.tar.gz` 237,266,322 B SHA-256 `08e8e97709d4f5e6f22afc9feeb4f8179d2771ee7f0aba17688a93dd027f76c7`，VM 核对 SHA 后解包到 `v72/`；payload 由 VM→Windows 下载并校验 `d4e67d02…5701` |

## 5. 实机结果（唯一一次，已完成）

- **设备与前置检查**：Windows `LULUZ` 上 `adb devices -l` 显示 `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1`，`ro.build.display.id=Flyme 12.7.0.0A`，电量 100%。`run-v72.ps1` 启动前再次校验 firmware/payload SHA。
- **时间线（`fastboot_v72.log`，SHA-256 `6fb16a9d137f7e546daa4aeeed2246095e8aeab45477887cdb8a72e394637a7a`）**：
  - 22:39:43.620 开始；22:39:49.482 `adb reboot bootloader` exit0；22:39:58.207 见 bootloader（14.587s）；22:39:58.491 `fastboot boot Mu-fairlady-v72.img` OKAY；
  - 22:40:25.701 见 `fairlady-uefi`（42.081s）；22:40:31.223 `fastboot stage v72 payload` OKAY（4.810s，163,840 KB）；22:40:31.301 `oem ramdisk` OKAY（0.035s）；
  - 采集 **92 份 live-log**（001 2.0s 至 092 119.0s）与 **8 张 1216×2640 BMP**（2.0/17.0/32.5/48.0/63.5/79.0/95.0/110.0s，每张 9,630,774 B = 54B 头 + 1216×2640×3）；
  - 22:42:31.581（120.23s）`oem reboot (resident)` exit0；22:42:44.388（133.05s）Android ADB 回连 `3B164G01TZH00000`（transport_id 6）；`rebootSent=True resetSeen=True resetAt=133.0467916 captures=100`，`EXITCODE=0`。
- **日志统计**：92/92 live-log `panic=0`；末份 `v72_live_log_092_119p0s.txt` header：`elapsed=117.896s heartbeat=27960 stage=479 stage_count=1696 fault=8754 stage_label=S6.30 XR 38 2 9 substage=1 label=S6.28 AMFI Q6 launchd_cache_loader 1 screen_ready=1 fb=1216x2640 row=4864`。91 行 marker 归并为 21 条唯一事件（`v72/evidence-v72/runtime/v72_markers_unique.txt`），`|AB`=0、`|EXS`=0、`rvffffff00`=0；`|TM` 出现在 7 份日志、`|SG` 出现在 70 份日志（因 journal 1024B 旋转重复保留）。
- **持久 journal**：最终 `panic_reason=` 973 字符，完整原文归档 `v72/evidence-v72/runtime/v72_exit_journal_final.txt`；关键事件首次可见日志：backboardd 62 `log_021 (elapsed=26.604s)`、SpringBoard 28 `log_024 (30.205s)`、backboardd 218 `log_026 (33.707s)`、SpringBoard 236 `log_032 (40.928s)`、backboardd 259 `log_033 (42.129s)`、SpringBoard 265/runningboardd 27 `log_034 (43.335s)`、ReportCrash 124/chronod 103 `log_037 (46.946s)`。
- **屏幕分析**（`v72_screen_analysis.json` + 目视 8 帧 contact sheet）：
  - 2.0s：`FAIRLADY XNU V31` / `ULTRA-EARLY SCREEN MARKER` + Apple logo + 底部 16 色诊断条，`nonblack_bbox [0,0,1216,2620]`；
  - 17.0s：黑底白 Apple logo + 底部统计条，bbox `[0,1111,1216,2534]`；
  - 32.5s：Apple logo 消失，仅中心 62×62 spinner + 底部统计条，bbox `[0,1289,1216,2534]`；32.5→48.0s 主区仅 spinner 区 1245 px 变化（max diff 72）；
  - 48.0→63.5s / 63.5→79.0s / 79.0→95.0s：主区 `changed_px_excl_bottom130=0`，仅底部条分别变化 472/428/432 px；95.0→110.0s 整帧 `changed_px_total=0, max=0`，两张 BMP SHA-256 同为 `ecbd49971a72e7b12426d01ed18353de45fcecb5eb8b086575ef6b8c02d466e1`；
  - 8 帧均无真实锁屏/桌面首帧，触控未验证；v72 的 spinner 主区在 48s 后即冻结，比 v71 更早停止更新。

## 6. 当前阻塞点与下一最小动作

- **阻塞点 1**：backboardd 在 `pc 0x24c8a81d0 / lr 0x1fc82d7dc` 自发 SIGABRT 的具体调用函数/异常符号未知；2048B stderr 槽为空，未捕获 abort 文本。三次间隔约 4–8s 复现，是 RunningBoard 反复杀 SpringBoard 的直接上游。
- **阻塞点 2**：launchd 1 在第三次 backboardd 崩溃（+41.773s）后约 43s 向 SpringBoard 265/runningboardd 27 发 SIGTERM 的触发机制（watchdog / 连续崩溃阈值 / shutdown policy）缺直接日志；只能确认 sender=launchd 1、PC/LR `0x24c8a3404/0x24c8b659c` 与时间顺序。
- **阻塞点 3**：v71 SpringBoard 286 exit255 的 syscall PC/LR 在 v72 未出现（0 `|EXS`），仍未回答。
- **阻塞点 4**：48s 后主区冻结、无真实锁屏/桌面帧；显示/合成栈（BackBoard/CoreAnimation/Adreno 840 GPU 等）需在进程稳定后再排查。
- **下一最小动作（v73，先静态）**：
  1. 用 v72 产物/符号表把 backboardd `pc 0x24c8a81d0`、`lr 0x1fc82d7dc` 映射到具体函数/调用点（结合 `WIC backbo<pid> f40000083 e0 k0` trace，+1~2s 后 abort）；在 v73 遥测中对 backboardd 增加 abort 前调用栈/异常或 mach exception 记录，并继续扩大/定位空 stderr 原因（是否未走 write、或日志被过滤）。
  2. 静态分析 launchd 1 `pc 0x24c8a3404 / lr 0x24c8b659c` 的调用路径（`kill`/SIGTERM 到 SpringBoard/runningboardd 与 SIGKILL 到 ReportCrash/chronod 的差异），确认是否同一 shutdown/teardown 函数；如需，记录 launchd job 退出状态/连续崩溃计数。
  3. 最小修复（不绕门禁）后用云 Mac 本地构建，再做最多一次 v73 RAM-only 实机；不要重复跑 v72/v71。

## 7. Git / 同步 / 清理状态

- VM 真源：`/home/user/build/unixnu-fairlady`，分支 `bringup/m0-build-chain`；基线 `f46dbae`，v72 源码/门禁提交 `5b2168c`；本轮实机证据与文档更新见新的 v72 文档/归档提交，不 push origin、不触发 Actions。大文件（macho/img/zip/bmp/jpg）不入 Git，按 tar+zip+SHA 同步。
- 证据归档：`v72/evidence-v72/windows/`（95 文件：92 live-log + `fastboot_v72.log` + `run-v72.ps1` + `sync-receipt-v72.txt`）；`v72/evidence-v72-windows-120s.zip` 389,415 B SHA `840e6ed07991990fcf0207c8044675add380df6d5c8f61a27e7e4963cf2a9ea7`（106 文件，含 8 BMP/analysis/markers/contact sheet/receipt）；`v72/evidence-v72/runtime/`（8 JPG、contact sheet、runtime_result.json、analysis json、markers、journal final）；双端 SHA-256 见 `v72/evidence-v72/windows-sha256-v72.txt` 与同步回执。
- 云 Mac 临时草稿 release `494687929` 已 DELETE；临时目录/文件清理状态见 HANDOFF/manifest 与交付记录；不在云 Mac 留 token/敏感信息。

## 8. 是否需要用户操作

- **本轮无需用户操作**：v72 唯一一次 RAM-only 已执行并自动 `oem reboot` 回 Flyme/ADB，Android ADB 已回连；无需物理强重启/插机/拍屏。后续 v73 实机前再按自动暂停条件确认（默认不授权任何 GPT/UFS/unixnu/NVRAM 写盘、flash/erase 或持久化 `set_active`）。
