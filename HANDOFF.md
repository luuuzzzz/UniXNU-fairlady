# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v71 停点（云 Mac 本地构建 + RAM-only 实机：持久 exit journal 生效，RunningBoard SIGKILL SpringBoard，runningboardd SIGTERM，仍静态菊花非桌面）

更新时间：2026-12-23 · 实现/构建 base `0863449`（`0863449510cd3616803604b71c4682d93ba7f122`），分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`；v71 为云 Mac 本地构建（未 push 触发 GitHub Actions）。本轮 RAM-only，未写 GPT/UFS/unixnu/NVRAM，未 flash/erase，未改 PE32，未绕任何门禁；设备已自动回 Flyme/ADB `3B164G01TZH00000`。

## 1. 当前停点

- **一句话**：v71 在云 Mac（M4/16G，macOS 27.2.1，Xcode 27.2，`/opt/homebrew`）本地真实编译并过全部门禁，得到 `kernel-v71.macho`（139,139,936 B，SHA-256 `c3a6484b...5ed036`）与 `Mu-fairlady-payload-v71.img`（160 MiB，SHA-256 `3458c2fc...41c348`，`verified: true`）；唯一一次 RAM-only 实机 120s 无 panic、到点 `oem reboot` 自动回 Android。**持久 exit journal + per-pid 最新 stderr 已生效**：直接观测到 SpringBoard 27/260 以 `SIGKILL (rv9) + os_reason namespace 15 RUNNINGBOARD code=0 flags=0x5` 被杀；SpringBoard 286 正常退出 255；runningboardd 28 以 `SIGTERM (rvf) ns2 code=f` 退出；backboardd 62/234/281 均 `SIGABRT (rv6 ns2 c6)`；chronod101/ReportCrash133 在 +52.5s 被 SIGKILL。93/93 日志 `panic=0`，`FBSDisplayMode`/`CASecureIndicatorLayerInvalidName`/`Invalid indicator name Camera`/`uncaught exception`/`preferredScale` 均 0 命中。屏幕 17.1/32.1s 仍是 Apple logo，47.1–109.3s 仅中心静态 spinner；v70 的电池/home indicator/info chrome 在 v71 8 帧中未出现；**不是完整锁屏/桌面，触控未验证**。
- **下一阻塞**：谁/哪条 RunningBoard assertion 或 watchdog 以 `OS_REASON_RUNNINGBOARD (ns15)` 终止 SpringBoard 27（+36.764s）/260（+47.321s）；谁给 runningboardd 28 发 SIGTERM；SpringBoard 286 正常退出 255 与 runningboardd SIGTERM 的因果/先后；backboardd `SIGABRT` 无 stderr 槽；+52.5s 批量 SIGKILL 的调用者归因。
- **硬约束状态**：仅 `adb reboot bootloader`、`fastboot boot`、`fastboot stage`、`oem ramdisk`、`oem screenshot`、`oem live-log`、`oem reboot`。无 flash/erase/UFS/GPT/unixnu/NVRAM 写，未持久化 `set_active`，未改 `kernel.json`/`payload.json` 资格；未 push 触发 CI；云 Mac 未留 GitHub token。

## 2. v71 最小修改与门禁

- `xnu12377/patches/0032-fairlady-v71-journal-and-stderr-trace.patch`：7,317 B，SHA-256 `f4028cf5fff6202a446c556699422c504398ae7c938fb2fd8396cf5f7125199f`：8×192B per-pid 最新 stderr 槽 + 1024B 持久 `fairlady_v71_journal` 镜像到 mailbox `panic_reason`；`fairlady_v71_journal_exit(p, rv)` 在 `proc_prepareexit` 记录 `|EX <name> <pid> rv<hex> ns<u_ns> c<hex_code> f<hex_flags> [<last stderr>]`，匹配 SpringBoard/backboardd/runningboardd/launchd/watchdogd/chronod/ReportCrash；仅 SpringBoard/backboardd 写 last-48 ring，过滤 `objc[`；`early_screen` 抑制 stage 6500..6599 IOKit 遥测 ring 写入。
- `xnu12377/patches/0033-fairlady-v71-writev-all-iov.patch`：887 B，SHA-256 `b1199bc5a1893d623691cad6a9de21cd69841ea09c950295e07cc537bd72cdc8`：`writev_uio` 捕获 8 个 iovec。
- 门禁：`tools/build-fairlady-xnu12377.sh` 与 `.github/workflows/xnu.yml` 加入 0032/0033 防半应用、apply、source/built-tree marker 断言；verify-payload 旧 marker 更新为 `fairlady_v59_trace_write(p, fd,`、`fairlady_v59_trace_write(p, fd, (no gate weakening)`、`iovp[fairlady_i].iov_base`（非弱化）；VM `.github/workflows/xnu.yml` 修改已单独 commit。

## 3. 云 Mac 构建、产物与静态核对

| 项 | 结果 |
| --- | --- |
| 云 Mac 环境 | `fairlady-m4`，Tailscale `100.86.50.50`，`chuzu@`，hostkey `SHA256:1HjvoBTkkzHourip+75rLHEzQmhEwAktRBwGlAEfCAc`；M4 16GB；macOS 27.2.1 Build 26B131；Xcode 27.2；Homebrew `/opt/homebrew`；python@3.12/cmake/ninja/gmake/mtools 已装；无 `llvm@18`（用 Xcode 自带 `llvm-objdump`/`llvm-nm` 软链）；裸 `cc` 需避免 Xcode toolchain 抢在 PATH 最前 |
| 本地构建 | 云 Mac 本地 overlay → binaries → board gate → v38 VerifiedRoot data → source fetch/verify → SMMU planner → `tools/build-fairlady-xnu12377.sh` → verify-payload → panic-entry；真实编译成功：`kernel_bytes=139139936, loadable=true, runtime_qualified=true, instruction_relocation_complete=true, device_runtime_tested=false`；`verify-payload`/`panic-entry` gate 通过；**未 push 触发 GitHub Actions** |
| kernel | `v71/kernel-v71.macho` 139,139,936 B，SHA-256 `c3a6484b777dd7f409db25164eb0d308f7b7f783f45abf7e4993df7e285ed036` |
| kernel.json | `v71/kernel-v71.json` SHA-256 `6d663fe874edb711ac31cf19deac7b29b6627f7cc64eabb79adc8a31f2445a16`；`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`（原样生成未手改） |
| payload | `v71/Mu-fairlady-payload-v71.img` 167,772,160 B SHA-256 `3458c2fce58ee1ec16d0d4529c2e254c36ae6cc9fe534afeac729e4ad441c348`；`v71/payload-v71.json` SHA-256 `605429a7b8846101eb19056f2cfbf2ff6dd016f4606ea71b468cadcdf50a0e6c`；`v71/verify-v71.log` SHA-256 `df70a7ebc86d2a6eacdaa402263422a680293bfbbaa5069fb22748b23108a726`，`verified: true` |
| ADT/trustcache/ramdisk | ADT 16,644 B `a17abc61317175d2d017a3dc3e04f293410aacc66418784c37dd3ff8f78be986`（root XML `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`）；trustcache 89,080 B `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`；ramdisk 1,085,568 B `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed）；kernel args 同 v70：`fbwidth=1206 fbheight=2622 fbpitch=460 native-ufs-root=1 native-ufs-diagnostics=1` |
| firmware & script | `v71/Mu-fairlady-v71.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v70 字节一致）；`v71/run-v71.ps1` 11,887 B SHA `987ed3932733dcaa9e36946dcb92cd82d62656935be78cbf0ff165b09f458536`（payload 守卫 `3458c2fc...`） |
| 静态/门禁 | `v71/static-checks.log`（strings 命中全部 V71 printf/symbol + `checks.runtime_qualified` 全 true + 离线 payload verify）；`v71/final-checks.log`（TOML/YAML/validate/test-adt/test-upstream/bash -n/git diff --check） |

## 4. 实机记录（唯一一次 RAM-only）

- **Windows 目录**：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v71`；`run-v71.ps1`、`Mu-fairlady-payload-v71.img`、`Mu-fairlady-v71.img`。20:50:53.727 CST 开始，20:50:57.572 `adb reboot bootloader` exit0；20:51:08.450 bootloader（10.9s）；20:51:08.736 `fastboot boot Mu-fairlady-v71.img` exit0；20:51:35.930 `fairlady-uefi`（27.2s）；20:51:41.449 `fastboot stage` exit0（163,840 KB，4.755s）；20:51:41.528 `oem ramdisk` exit0；截图 2.0/17.1/32.1/47.1/62.6/78.2/93.7/109.3s；20:53:42.266（120.69s）`oem reboot` exit0；20:53:55.075（133.50s）Android ADB `3B164G01TZH00000` 回连；`rebootSent=True resetSeen=True resetAt=133.4976189 captures=101`，脚本 exit0。
- **采集**：93 live-log（001–093，elapsed 0.937–118.891s）+ 8 BMP（1216×2640×24bpp，9,630,774 B each）+ `fastboot_v71.log` + `run-v71-console.log` + `run-v71.ps1` = 104 文件；`v71/windows-sha256-v71.txt` 104/104 OK；原始 zip `v71/evidence-v71-windows-120s.zip` 363,743 B SHA `d6869b1b0dad129a3a90a0deaee35c9b0b74edd81febcbce33873841f8a32fb0`。
- **日志**：93/93 `panic=0`。末份 `v71_live_log_093_120p0s.txt`：`heartbeat=29776 stage=479 stage_count=1801 panic=0 fault=9324 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.891s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；fault `hk=9324 vf_ok=6211 vf_fail=235 fast_ok=2878 recover_ok=0`。故意样本文本 0 命中（见 §1）；`panic_reason` 原样保存 v71 journal（见 docs §5）。
- **进程要点**：
  - SpringBoard 27：早期 stderr 环 +23.616/+24.472/+25.486s 有 `SpringBoard[27:216]`（`Unbalanced calls to begin/end appearance transitions for <SBCoverSheetPrimarySlidingViewController...>`、`#configurationUpdateManager longPressBehavior...`）；`EX 27 9` +36.764s，journal `rv9 ns15 c0 f5` = SIGKILL + RunningBoard namespace code0 flags NO_CRASH_REPORT|FROM_USERSPACE；最后 stderr 槽 `objc[27]: Class MSDTestPreferences ...`（重复类警告，192B 截断）。SP27 未入 ring。
  - SpringBoard 260：`SP +40.493s` → `EX 260 9` +47.321s，journal `rv9 ns15 c0 f5`；SpringBoard 286：`SP +47.387s` → 在 +49.5..+50.688s 正常退出 255（`rvffffff00 ns0 c0 f0`）；之后无新 SpringBoard spawn。
  - runningboardd 28：`SP +4.322s` → 在 +49.5..+50.688s `rvf ns2 cf f0` = SIGTERM；之后无新 runningboardd spawn。RunningBoard 对 27/260 的 SIGKILL 早于 runningboardd 自身 SIGTERM。
  - backboardd：62 `SP +5.561s→EX +28.069s rv6 ns2 c6`；234 `SP +36.300s→EX +39.507s rv6 ns2 c6`；281 `EX +49.420s rv6 ns2 c6`；均 SIGABRT，无 stderr 槽。
  - watchdogd：53 +3.950→EX0 +10.225；226 +34.588→EX0 +37.951；269 +43.981→EX0 +48.913；chronod101 +6.417→EX9 +52.519；ReportCrash133 +11.610→EX9 +52.579；+36.764..+37.755s 与 +52.513..+52.601s 两波大量 daemon rv9 退出（详见 docs）。
- **屏幕（`v71/evidence-v71/runtime/`）**：2.0s V31 marker（nonblack 850,492）；17.1s 与 32.1s 黑底白色 Apple logo + 底部 stats 行（nonblack 50,794/50,890；两帧主区 y<2500 逐像素完全一致 max diff 0）；47.1s 起至 109.3s 仅中心静态 62×62 spinner（bbox 577,1289–639,1351，主区非黑 1,191）+ 底部 stats 行，五帧主区逐像素完全一致（max diff 0），无锁屏文字/壁纸/电池/home indicator/info chrome；**不是完整锁屏/桌面，触控未验证**。

## 5. 归档与同步

- VM 归档：`docs/2026-12-23-v71-journal-stderr.zh.md`、`porting.toml`（device.summary + firmware/diagnostics 追加）、`HANDOFF.md`、`v71/evidence-v71/runtime/runtime_result.json`、`v71-runtime-manifest.csv`、8 JPG、`v71_screens_contact.jpg`、`v71_stderr_writes.json`、`v71/manifest-v71.json`、`v71/SHA256SUMS-v71.txt`、`v71/static-checks.log`、`v71/final-checks.log`、`v71/sync-v71-text.tar.gz`。
- 回传：云 Mac 临时 GitHub 草稿 release `494536988`（tag `v71-transfer-temp`）分片上传，token 已删；VM 已核对 SHA-256 `54686916...` 并解包到 `v71/`；原始 Windows 证据 104 文件已 zip 回传并核对。**已清理（2026-12-23）**：草稿 release `494536988` 及 assets 已 DELETE（404 确认）；云 Mac `/tmp/v71*`、`$HOME/fairlady-v71-out`、`$HOME/fairlady-v71-local-build.tar.gz`、`~/actions-runner`（凭据/`_work`）已删除，无 `http.server`/actions-runner 存活进程，`find` 验证无残留；token 未留 Mac。
- Git：VM 为唯一真源；大文件不入 Git。首版同步包 `v71/sync-v71-text.tar.gz` 793,251 B SHA `3914e3c8...fff79` 已解包到 Windows `...\new-chat-2\v71\sync\`：24 文件、SHA256SUMS 匹配 23/23（0 bad）、原始运行证据 104/104 MATCH；回执 `v71/sync-receipt-v71.txt`（`SYNC_SHA ok=23 bad=0 skip=12`、`RUN_104_SUMMARY ok=104 bad=0 miss=0 total=104`）与 `v71/sync-v71-files-sha256.txt`；追加本记录后重生成最终包再同步。

## 6. 下一步 v72

1. 静态反查 `OS_REASON_RUNNINGBOARD (ns15)` 的调用者/assertion：RunningBoard `terminate_with_payload`、launchd job 超时、watchdog/purge、RBSAssertion 过期等路径；在 `proc_prepareexit`/`proc_terminate` 记录发送者 pid/name/stack hash 与 os_reason payload 文本。
2. 追踪谁向 runningboardd 28 发送 SIGTERM（`ns2 cf`）及 SpringBoard 286 exit 255 的触发链；采集 launchd 对 SpringBoard job 的退出状态/重启节流信息。
3. 为 SpringBoard/backboardd 增加 2KB 环形 stderr（不只最后 192B），捕获 backboardd SIGABRT 前的 last messages/crash exception。
4. 保持 RAM-only 与全部硬约束；先云 Mac 本地构建+静态门禁，再最多一次实机；触控留待锁屏/桌面首帧后阶段 D。

## 7. 硬约束

- 不重写/修改 GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档。
- 每轮先静态核对+本地构建/静态门禁通过，再做最多一次 RAM-only 实机；未实机前不写“已进桌面/触控可用”；已回 Flyme 不重复启动。
- 自动暂停：需要用户物理强重启、插机、进 bootloader、拍屏；需要改 GPT/写 UFS/重写 unixnu/持久化 `set_active`；需要改 PE32/绕门禁/伪造资格；已进入真实锁屏/桌面需目视确认。

## 8. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-23-v71-journal-stderr.zh.md`；配置记录：`porting.toml`、`HANDOFF.md`。
- 构建：`v71/kernel-v71.macho`、`v71/kernel-v71.json`、`v71/Mu-fairlady-payload-v71.img`、`v71/payload-v71.json`、`v71/verify-v71.log`、`v71/Mu-fairlady-v71.img`、`v71/run-v71.ps1`、`v71/logs/*`、`v71/static-checks.log`。
- 证据：`v71/evidence-v71/windows/`（104 文件）、`v71/evidence-v71-windows-120s.zip`、`v71/evidence-v71/runtime/`（runtime_result.json、v71-runtime-manifest.csv、8 JPG、contact sheet、v71_stderr_writes.json）。
- 归档清单：`v71/manifest-v71.json`、`v71/SHA256SUMS-v71.txt`、`v71/final-checks.log`、`v71/sync-v71-text.tar.gz`。
- Windows 原始运行目录：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v71`。
- 云 Mac 临时输出：`chuzu@100.86.50.50` 上 `$HOME/fairlady-v71-out`、`$HOME/fairlady-v71-local-build.tar.gz`、`/tmp/v71*`、`~/actions-runner` 均已清理；租期到期 `2026/12/24 06:15:15`。