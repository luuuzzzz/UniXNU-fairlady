# v71：持久 exit journal + SpringBoard/backboardd stderr 遥测与云 Mac 本地构建（2026-12-23）

## 1. 当前阶段与假设

- **阶段 A（显示断言/Camera 异常已消除；SpringBoard/backboardd 启动期存活与退出根因定位）**。v70 已确认 47.7s 出现电池/home indicator/info 原生 UI chrome，但 62s 后只剩静态菊花；猜测 SpringBoard 在启动期被 SIGKILL/异常终止，backboardd 同时因兼容性/权限/服务缺失异常退出，导致渲染不再刷新。
- **v71 目标**：不改任何 UI 逻辑，只加最小持久遥测：记录关键进程（SpringBoard/backboardd/runningboardd/launchd/watchdogd/chronod/ReportCrash）在 `proc_prepareexit` 的完整 wait status + os_reason namespace/code/flags，以及 per-pid 最新 192B stderr 摘要；镜像到持久 1024B journal 并写入 mailbox `panic_reason`，突破 last-48 ring 被高频 SP/EX 覆盖的问题；同时让 `writev_uio` 捕获全部 iovec（最多 8）而不是只捕获第一个。
- **硬约束**：RAM-only；不写 GPT/UFS/unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商 PE32、不手改 `kernel.json`/`payload.json` 资格、不绕过/弱化 fail-closed 门禁；GitHub Actions 排队失败不作为本轮依据，本轮改为云 Mac 本地构建（未 push 触发 CI）。

## 2. 最小修改与门禁

- `xnu12377/patches/0032-fairlady-v71-journal-and-stderr-trace.patch`：7,317 B，SHA-256 `f4028cf5fff6202a446c556699422c504398ae7c938fb2fd8396cf5f7125199f`。
  - `bsd/kern/kern_exec.c`：8×192B per-pid 最新 stderr 槽 + 1024B 持久 `fairlady_v71_journal`；`fairlady_v71_journal_exit(p, rv)` 在 `bsd/kern/kern_exit.c` `proc_prepareexit` 记录 `|EX <name> <pid> rv<hex> ns<u_ns> c<hex_code> f<hex_flags> [<last stderr>]`；匹配 SpringBoard/backboardd/runningboardd/launchd/watchdogd/chronod/ReportCrash。
  - 仅 SpringBoard/backboardd 写 last-48 ring，过滤 `objc[` 重复类警告；`early_screen` 过滤 stage 6500..6599 的 IOKit 遥测 ring 写入，减少对关键节点的覆盖。
- `xnu12377/patches/0033-fairlady-v71-writev-all-iov.patch`：887 B，SHA-256 `b1199bc5a1893d623691cad6a9de21cd69841ea09c950295e07cc537bd72cdc8`；`writev_uio` 捕获 8 个 iovec，经 `fairlady_v59_trace_write(p, fd, iovp[fairlady_i].iov_base, ...)` 输出。
- 门禁：`tools/build-fairlady-xnu12377.sh` 与 `.github/workflows/xnu.yml` 加入 0032/0033 防半应用、apply、source marker、built-tree/verify-payload marker 断言；`verify-payload` 首次因旧 marker（`iovp[0]`）失败，最小更新为检查 `fairlady_v59_trace_write(p, fd, (no gate weakening)`、`fairlady_v59_trace_write(p, fd,`、`iovp[fairlady_i].iov_base`；VM `.github/workflows/xnu.yml` 已修改并单独提交。

## 3. 云 Mac 本地构建、产物与静态核对

| 项 | 结果 |
| --- | --- |
| 构建环境 | 云 Mac `M4-16G-X55`（Tailscale `fairlady-m4`, `chuzu@100.86.50.50`），macOS 27.2.1 Build 26B131，Xcode 27.2，完整 Xcode 已安装，Homebrew `/opt/homebrew`；安装 python@3.12、cmake、ninja、gmake、mtools；使用 Xcode 自带 `llvm-objdump`/`llvm-nm` 软链，未安装 `llvm@18`（大包不可用，跳过不影响构建）；注意不能把 Xcode toolchain 放在 `PATH` 最前，否则裸 `cc` 找不到 `string.h` |
| 本地构建 | overlay → binaries → board gate → v38 VerifiedRoot data → source fetch/verify → SMMU planner → `tools/build-fairlady-xnu12377.sh` → verify-payload → panic-entry；真实编译成功：`kernel_bytes=139139936, loadable=true, runtime_qualified=true, instruction_relocation_complete=true, device_runtime_tested=false`；`verify-payload`、`panic-entry` gate 通过；无 GitHub Actions dispatch |
| kernel | `v71/kernel-v71.macho` 139,139,936 B，SHA-256 `c3a6484b777dd7f409db25164eb0d308f7b7f783f45abf7e4993df7e285ed036` |
| kernel.json | `v71/kernel-v71.json` SHA-256 `6d663fe874edb711ac31cf19deac7b29b6627f7cc64eabb79adc8a31f2445a16`；`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`（原样生成未手改） |
| 静态核对 | `v71/static-checks.log`：`strings` 命中 `\|EX %s %d rv%x ns%u c%llx f%llx`、`_fairlady_v71_journal_exit`、`_fairlady_v71_is_key_name`、`fairlady_v71_msgs`、`fairlady_v59_trace_write`、`W%x.%d.%u %s`；`checks.runtime_qualified` 全 true；离线 payload 校验 `verified: true` |
| 门禁 | `v71/final-checks.log`：TOML/YAML 解析 OK、`validate_fairlady_config.py`、`test-adt.py`、`test-upstream.py`、`bash -n tools/build-fairlady-xnu12377.sh`、`git diff --check` 均通过 |

## 4. payload 与文件回传

- payload 沿用 v70 全部运行时输入与 kernel args：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`；未改 ADT/trustcache/ramdisk/PE32。
- `v71/Mu-fairlady-payload-v71.img`：167,772,160 B（160 MiB），SHA-256 `3458c2fce58ee1ec16d0d4529c2e254c36ae6cc9fe534afeac729e4ad441c348`；`v71/payload-v71.json` SHA-256 `605429a7b8846101eb19056f2cfbf2ff6dd016f4606ea71b468cadcdf50a0e6c`；`v71/verify-v71.log` SHA-256 `df70a7ebc86d2a6eacdaa402263422a680293bfbbaa5069fb22748b23108a726`，`verified: true`。
- ADT 16,644 B SHA-256 `a17abc61317175d2d017a3dc3e04f293410aacc66418784c37dd3ff8f78be986`；root-matching XML SHA-256 `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`；trustcache 89,080 B SHA-256 `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`；ramdisk 1,085,568 B SHA-256 `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed）。
- 固件 `v71/Mu-fairlady-v71.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v70 字节一致）；`v71/run-v71.ps1` 11,887 B SHA-256 `987ed3932733dcaa9e36946dcb92cd82d62656935be78cbf0ff165b09f458536`（payload guard 已更新为 `3458c2fc...`）。
- 云 Mac→Windows 因 Tailscale DERP 仅约 130–200KB/s，临时使用 fork 草稿 release `494536988`（tag `v71-transfer-temp`）分片上传；Mac 侧 GitHub token 仅经 stdin 临时配置使用后删除，未写入脚本/日志；草稿 release 为临时传输用，已删除。Windows 下载后核对 payload/firmware/run 脚本 SHA-256 一致。

## 5. 实机记录（唯一一次 RAM-only）

- **唯一一次实机**：Windows `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v71\run-v71.ps1`；2026-12-23 20:50:53.727 CST 开始，20:50:57.572 `adb reboot bootloader` exit0，20:51:08.450 bootloader（10.9s），20:51:08.736 `fastboot boot Mu-fairlady-v71.img` exit0，20:51:35.930 `fairlady-uefi`（27.2s），20:51:41.449 `fastboot stage` exit0（163,840 KB，4.755s），20:51:41.528 `oem ramdisk` exit0，20:53:42.266（120.69s）常驻 loader `oem reboot` exit0，20:53:55.075（133.50s）Android ADB `3B164G01TZH00000` 回连；`rebootSent=True resetSeen=True resetAt=133.4976189 captures=101`，脚本 exit0。
- **采集**：93 份 live-log + 8 张 BMP + `fastboot_v71.log` + `run-v71-console.log` + `run-v71.ps1` = 104 文件；`v71/windows-sha256-v71.txt` 104/104 OK；`v71/evidence-v71-windows-120s.zip` 363,743 B SHA-256 `d6869b1b0dad129a3a90a0deaee35c9b0b74edd81febcbce33873841f8a32fb0`。
- **内核存活与错误检索**：93/93 `panic=0`。末份 `v71_live_log_093_120p0s.txt`：`heartbeat=29776 stage=479 stage_count=1801 panic=0 fault=9324 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.891s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；fault `hk=9324 vf_ok=6211 vf_fail=235 fast_ok=2878 recover_ok=0`。93 份日志中 `FBSDisplayMode`、`CASecureIndicatorLayerInvalidName`、`Invalid indicator name Camera`、`uncaught exception`、`preferredScale` 全部 0 命中；仅 `MSDTestPreferences`/`objc[` 出现在持久 `panic_reason` 的 64 份日志中（重复类警告，非异常）。
- **持久 exit journal 首次生效**（末份 `panic_reason` 原样）：
  `|EX launchd 6 rv1 ns0 c0 f0|EX launchd_cache_l 23 rv0 ns0 c0 f0 [Cache sent to launchd successfully]|EX watchdogd 53 rv0 ns0 c0 f0|EX backboardd 62 rv6 ns2 c6 f0|EX SpringBoard 27 rv9 ns15 c0 f5 [objc[27]: Class MSDTestPreferences is implemented in both /System/Library/PrivateFrameworks/MobileStoreDemoKit.framework/MobileStoreDemoKit (0x294d9d120) and /System/Library/SpringBoardPlugin]|EX watchdogd 226 rv0 ns0 c0 f0|EX backboardd 234 rv6 ns2 c6 f0|EX SpringBoard 260 rv9 ns15 c0 f5|EX watchdogd 269 rv0 ns0 c0 f0|EX backboardd 281 rv6 ns2 c6 f0|EX SpringBoard 286 rvffffff00 ns0 c0 f0|EX runningboardd 28 rvf ns2 cf f0|EX chronod 101 rv9 ns2 c9 f0|EX ReportCrash 133 rv9 ns2 c9 f0`
- **字段解码（XNU `bsd/sys/reason.h` + `kern_exit.c`）**：
  - `rv` 为 wait status 十六进制：`rv9` = WTERMSIG 9 `SIGKILL`；`rv6` = WTERMSIG 6 `SIGABRT`；`rvf` = WTERMSIG 15 `SIGTERM`；`rvffffff00` = 16-bit `0xff00`，WIFEXITED 且 exit code 255（正常退出 255）；`rv0` 正常退出 0。
  - `ns` 为 os_reason namespace：`0`=INVALID、`2`=SIGNAL、`15`=`OS_REASON_RUNNINGBOARD`（旧 ASSERTIOND）、`20`=WATCHDOG；`f` 为 flags 位掩码：`0x1`=NO_CRASH_REPORT、`0x4`=FROM_USERSPACE，故 `f5`=`0x5`=`NO_CRASH_REPORT|FROM_USERSPACE`。
- **进程时序（持久 journal + 全 live-log SP/EX/XR 聚合）**：
  - **SpringBoard 27**：SP 未落入 last-48 ring（pid27 在早期即以低 PID 启动）；+23.616/+24.472/+25.486s stage=664 stderr 环可见 `SpringBoard[27:216]`（包括 `Unbalanced calls to begin/end appearance transitions for <SBCoverSheetPrimarySlidingViewController: 0x116f29800>` 与 `#configurationUpdateManager longPressBehavior: 0 previousValue: 0`）；**+36.764s `EX 27 9 SpringBoard`**，journal `rv9 ns15 c0 f5` = SIGKILL，退出原因 namespace 为 **RunningBoard**，code=0，flags=NO_CRASH_REPORT|FROM_USERSPACE；最后 stderr 槽为 `objc[27]: Class MSDTestPreferences is implemented in both ...`（重复类警告，192B 截断）。
  - **SpringBoard 260**：`SP 260 +40.493s` → **`EX 260 9 +47.321s`**（存活 6.828s），journal `rv9 ns15 c0 f5`（SIGKILL，RunningBoard 原因，无 stderr 槽）。
  - **SpringBoard 286**：`SP 286 +47.387s` → 在 +49.5..+50.688s 间 **正常退出 255**（`rvffffff00 ns0 c0 f0`，无 RunningBoard 原因）；此后日志无新的 SpringBoard spawn。
  - **runningboardd 28**：`SP 28 +4.322s` → 在 +49.5..+50.688s 间 **`rvf ns2 cf f0` = SIGTERM**（signal namespace，code=15=SIGTERM）；此后日志无新的 runningboardd spawn。**RunningBoard 27/260 的 SIGKILL 发生在 runningboardd 自己退出之前**，而 SpringBoard 286 正常退出 255 与 runningboardd SIGTERM 同窗口，先后顺序尚不能从保存日志精确到毫秒。
  - **backboardd**：pid62 `SP +5.561s` → `EX +28.069s` `rv6 ns2 c6 f0`（SIGABRT）；pid234 `SP +36.300s` → `EX +39.507s` `rv6 ns2 c6 f0`；pid281 `EX +49.420s` `rv6 ns2 c6 f0`（SIGABRT）；无捕获 stderr。
  - **watchdogd**：pid53 `SP +3.950s` → `EX +10.225s rv0`；pid226 `SP +34.588s` → `EX +37.951s rv0`；pid269 `SP +43.981s` → `EX +48.913s rv0`。
  - **chronod/ReportCrash**：chronod101 `SP +6.417s` → `EX +52.519s rv9 ns2 c9`（SIGKILL）；ReportCrash133 `SP +11.610s` → `EX +52.579s rv9 ns2 c9`。
  - **批量退出波**：+36.764..+37.755s 一批 rv9 退出（SpringBoard27、Accessibility139、PosterBoard135、MauiAUSP223、Setup208、SiriAUSP225、MacinTalkAUSP227、KonaSynthesizer224、PersonalHotspot219、ToggleAirplaneMode213、GCWidgets212、AdaptiveMusic220、BatteriesAvocado218 等）；+52.513..+52.601s 一批 rv9 SIGKILL（locationd69、modelcatalog180、dasd76、healthd37、ScreenTimeAgent181、amsaccountsd91、tccd40、fitnessintelligence236、nanoregistry132、chronod101、iconservicesagent211、akd160、assistantd30、wirelessinsights148、networkserviceproxy149、mobileassetd110、UserEventAgent25、financed199、biomed45、generativeexperiments198、mobileactivationd120、nehelper134、ReportCrash133、passd79 等）。这些退出的 os_reason 未在 journal 覆盖（非关键进程），不能仅凭 SIGKILL 断言同一调用者。
- **屏幕证据（8 张 BMP→JPG，`v71/evidence-v71/runtime/`）**：
  - 2.0s：`FAIRLADY XNU V31 / ULTRA-EARLY SCREEN MARKER` 占位（nonblack 850,492，bbox 0,0–1216,2620）。
  - 17.1s：黑底白色 Apple logo + 底部 stats 行（nonblack 50,794；主区 y<2500 非黑 44,786，bbox 0,1111–1216,2534）。
  - 32.1s：仍是黑底白色 Apple logo（nonblack 50,890）；与 17.1s 主区 y<2500 逐像素完全一致（max diff 0，changed>8=0），仅底部 stats 行变化（1,912 px）。
  - 47.1s：Apple logo 消失，中心静态 62×62 spinner（bbox 577,1289–639,1351，主区非黑 1,191）+ 底部 stats 行；无锁屏文字/壁纸/电池/home indicator/info chrome；nonblack 7,272。
  - 62.6/78.2/93.7/109.3s：中心静态 spinner + 底部 stats 行；四帧与 47.1s 主区 y<2500 全部逐像素一致（max diff 0）；主区非黑均 1,191，总 nonblack 7,379/7,451/7,311/7,395，相邻帧差异均仅在底部 288–400 px。v70 在 47.7s 曾出现电池/home indicator/info，但 v71 8 帧未出现；**仍不是完整锁屏/桌面，触控未验证**。

## 6. 归档与双端同步

- VM 归档：`docs/2026-12-23-v71-journal-stderr.zh.md`、`porting.toml`、`HANDOFF.md`、`v71/evidence-v71/runtime/runtime_result.json`、`v71-runtime-manifest.csv`、8 JPG、`v71_screens_contact.jpg`、新增 `v71_stderr_writes.json`、`v71/manifest-v71.json`、`v71/SHA256SUMS-v71.txt`、`v71/static-checks.log`、`v71/final-checks.log`、`v71/sync-v71-text.tar.gz`。
- Windows 原始运行目录：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v71`；原始 zip 已校验 104/104。VM 为 Git 真源；大文件（img/macho/zip/bmp/jpg/evidence）不入 Git。
- 清理完成（2026-12-23）：GitHub 草稿 release `494536988` 已 DELETE 并 404 确认删除；云 Mac `/tmp/v71*`（含 parts/上传日志/env/steps）、`$HOME/fairlady-v71-out`、`$HOME/fairlady-v71-local-build.tar.gz`、`~/actions-runner`（凭据/`_work`）已删除，`http.server 8080` 与 actions-runner 无存活进程，`find` 验证无残留；token 未留 Mac。
- 双端同步：`v71/sync-v71-text.tar.gz` 793,251 B SHA-256 `3914e3c8234de71295deedd720ac41993ed08680300b3941db40a0369bbfff79`（CDN `https://aka.doubaocdn.com/s/EmM3vQFVuy`）解包到 Windows `...\new-chat-2\v71\sync\`：24 文件，`SHA256SUMS-v71.txt` 匹配 23/23（SUMS 自身不参与）0 bad；Windows 原始证据 104/104 MATCH（`RUN_104_SUMMARY ok=104 bad=0 miss=0 total=104`）；回执 `v71/sync-receipt-v71.txt` 与 `v71/sync-v71-files-sha256.txt`。追加本记录后重生成 manifest/SHA 并做最终文本同步。

## 7. 结论与下一最小动作（v72）

- **已闭环**：v71 journal 直接证明 SpringBoard 27/260 以 `SIGKILL + os_reason namespace 15 RUNNINGBOARD code=0 flags=0x5` 退出；SpringBoard 286 正常退出 255；runningboardd 28 以 `SIGTERM ns2 code=f` 退出；backboardd 三次 `SIGABRT (rv6 ns2 c6)`；chronod/ReportCrash 在 +52.5s 被 SIGKILL。无 panic；93/93 panic=0。
- **尚未证明**：谁/哪条 assertion 或 watchdog 以 RunningBoard namespace 杀掉 SpringBoard 27/260；谁给 runningboardd 28 发 SIGTERM；SpringBoard 286 exit 255 与 runningboardd 退出先后因果；backboardd SIGABRT 的调用栈/异常文本（其 stderr 槽为空）；53s 后静态 spinner 是否纯由 runningboardd 缺失导致。
- **v72 最小动作（仅静态+一次 RAM-only，先本地构建）**：静态反查 `OS_REASON_RUNNINGBOARD` 的调用路径（RunningBoard/launchd `terminate_with_payload`、assertion 过期、watchdog timeout）；在 `proc_prepareexit`/`proc_terminate` 记录调用者（发送信号的 pid/进程名/stack 轻量 hash）与 os_reason payload 文本（若可安全读取）；对 runningboardd 的 SIGTERM 记录发送者；捕获 SpringBoard 27 完整 stderr 前 2KB（按环形字节流而非仅最后 192B）与 launchd 对 SpringBoard job 的 `last_exit_status`；保持 RAM-only 与全部硬约束，本地构建/静态门禁通过后才考虑一次实机；触控留待桌面首帧出现后阶段 D。