# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v72 停点（云 Mac 本地构建 + 唯一一次 RAM-only 实机 + 证据归档）

更新时间：2026-12-23 · 基线 commit `f46dbae`、v72 源码/门禁提交 `5b2168c`（分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`）；v72 为云 Mac 本地构建（未 push、未触发 GitHub Actions），实机全程 RAM-only，未执行任何 GPT/UFS/unixnu/NVRAM 写盘、未 flash/erase、未持久化 `set_active`。

## 1. 当前停点

- **一句话**：v72 已完成唯一一次 RAM-only 实机（120s 观察 + 自动 `oem reboot` 回 Flyme 12.7），92/92 live-log `panic=0`，Android ADB 已回连；退出链由新遥测直接证明，但仍未进锁屏/桌面（中心静态 spinner，48s 后主区冻结），触控未验证。
- **实测退出链**：
  1. **backboardd 62/218/259 三次自行向自己发 SIGABRT**：`|SG Tbackboardd <pid> Cbackboardd <pid> sg6 ns2 c6 f0 sp<pid> sn=backboardd pc24c8a81d0 lr1fc82d7dc` + `|EX backboardd <pid> rv6 xh0 ns2 c6 f0 sp<pid> sn=backboardd`；stage EX +25.739s/+33.622s/+41.773s；caller=target=sender=backboardd，属普通 SIGABRT，**不是 ns23 GUARD**；2048B stderr 槽三次均为空。各自 abort 前 1.3–1.7s 有 `WIC backbo<pid> f40000083 e0 k0` trace。
  2. **runningboardd 27（RunningBoard）SIGKILL SpringBoard 28/236**：`|TM TSpringBoard <pid> Crunningboardd 27 sg9 ns15 c0 f5 sd=<RBSTerminateContext| explanation:/usr/libexec/backboardd respawn reportType:None maxTerminationResistance:Interactive> pc24c8b0efc lr28682bd9c`，`|EX` 同 reason；stage EX +29.685s / +39.999s。SpringBoard 28 的 603B stderr tail 含 `SBCoverSheetPrimarySlidingViewController` 过渡不平衡 + `longPressBehavior: 0 previousValue: 0`；236 为空。
  3. **launchd 1 SIGTERM SpringBoard 265 与 runningboardd 27**：约 43s（首次见 `elapsed=43.335s` log_034）：`|SG TSpringBoard 265 Claunchd 1 sg15 ns2 cf f0 sp1 sn=launchd pc24c8a3404 lr24c8b659c` + `|EX SpringBoard 265 rvf xh0 ns2 cf f0 sp1 sn=launchd`；runningboardd 27 同；此后无新 runningboardd/SpringBoard。SB265 于 +40.171s spawn，存活 <≈3.2s。
  4. **系统级联退出**：约 +42.985s 起大量 daemon `|EX`；launchd 1 同时 `pc24c8a21b8 lr10004bd54` 向 ReportCrash 124、chronod 103 发 `sg9 ns2 c9 f0` SIGKILL（stage EX +45.840/+45.883s），随后全进程退场；日志持续到 118.99s 且 `panic=0`。
  5. **未证明**：launchd 进入 teardown 的具体触发（时间紧接第三次 backboardd crash，可能为崩溃循环/watchdog 策略，但无直接原因字符串）；backboardd `pc24c8a81d0/lr1fc82d7dc` 的具体异常符号；v71 SpringBoard286 exit255 在 v72 未复现（0 `|EXS`、0 `rvffffff00`）。
- **上一版基线 v71**：SpringBoard 27/260 被 RunningBoard ns15 SIGKILL、SpringBoard 286 exit255、runningboardd 28 SIGTERM、backboardd 62/234/281 SIGABRT、static spinner；v72 补齐 sender/assertion 并确认 backboardd 为自发 SIGABRT。

## 2. v72 最小修改与门禁

- `xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch`：575 行，18,891 B，SHA-256 `7d25278776fcaf8998651c5353d2bd6b00f404899a78c621fc363a8bd47fdd75`：8 slots × 2048B 滚动 stderr（保留末 2047B，copyin chunk≤512B，过滤 `objc[` 写入）、1024B 旋转 journal；`|TM/|AB/|SG` 解析 kcdata PID/PROCNAME/USER_DESC/USER_PAYLOAD 并记录 caller/target/signum/ns/code/flags/sp/sn/sd/pc/lr；`|EXS` 记录非 0 exit() syscall PC/LR；`|EX` 追加 `xh` 与 `[st<len>:<tail>]`。
- `tools/build-fairlady-xnu12377.sh`：SHA-256 `f3d91a7967ef47b945253702e1bb47d5c444c7eab3b79de4183d869e2c4d7623`；0034 防半应用/apply/source/built marker 断言 + v59 多 iovec gate 更新（全部 fail-closed，未弱化）。编译期修复：`kern_exec.c` 补 `machine_thread_pc` 声明；`kern_exit.c` 原型改 `struct os_reason *reason`。
- 未改厂商 PE32，未手改 `kernel.json`/`payload.json` 资格，`.github/workflows/xnu.yml` 未改、未触发 Actions。

## 3. 云 Mac 构建、产物与静态核对

| 项 | 结果 |
| --- | --- |
| 构建环境 | 云 Mac `fairlady-m4`（Tailscale `chuzu@100.86.50.50`，hostkey `SHA256:1HjvoBTkkzHourip+75rLHEzQmhEwAktRBwGlAEfCAc`）；M4 16GB，macOS 27.2.1 Build 26B131，Xcode 27.2，完整 iPhoneOS27.2 SDK，Homebrew `/opt/homebrew`；本地构建，未触发 Actions |
| 本地构建 | `bash tools/build-fairlady-xnu12377.sh > build4.log` 成功（无 error/BLOCKED；前序失败日志保留）；`verify-payload` 与 `panic-entry.py` 通过（后者首跑缺 `DiagFont.h`，补齐后 PASS） |
| kernel | `v72/kernel-v72.macho` **139,156,776 B**，SHA-256 `f94a893082d80308d4b8cb5a744d0eeb1c57bbfd4cc547bf81df69b7289af438` |
| kernel.json | `v72/kernel-v72.json` 15,317 B SHA `a02203e5c3f3ce3315642cebd2d69b3cdf15f9e82d0db7a6b84af6c4c4865773`；原样：loadable/runtime_qualified/instruction_relocation_complete=true，device_runtime_tested=false |
| payload | `v72/Mu-fairlady-payload-v72.img` **167,772,160 B** SHA `d4e67d021d261192c477dddcb75e8d787aec10e56bfe7d0c7943853b5a175701`；`payload-v72.json` SHA `cc25345d…22f9e0`；`verify-v72.log` SHA `bf361db7…de550`，`verified: true`，`content_bytes=140,469,339` |
| ADT/trustcache/ramdisk | ADT 16,644 B SHA `6dfcc94783b0d4a8048904484766bc37baccd3f9e83dd85e335124f926942bc2`（每轮新 random-seed，与 v71 不同；root XML `47c22029…d7ad`、trustcache `ff0ed48a…ee1c`、ramdisk `de31befd…bc1f6ed`、unixnu.toml `38228143…e171` 不变）；kernel args 沿用 v71（`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`） |
| firmware & script | `v72/Mu-fairlady-v72.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v71/v70 字节一致）；`v72/run-v72.ps1` 11,886 B SHA `d612715c4fbf819e0f637fabce4a96838f9c273b615a6f4bddc3d9a6b6408f97`（payload/firmware guard 已更新） |
| 静态核对 | `v72/static-checks.log` SHA `65f6c072…af506` 通过；`panic-entry-v72.log` SHA `f4476603…bc54f` PASS；实机前 payload/firmware SHA 再次核对一致 |

## 4. 实机记录（唯一一次，已完成）

- **前置**：Windows `LULUZ` `adb devices -l` 显示 `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1`，`ro.build.display.id=Flyme 12.7.0.0A`，电量 100%；`run-v72.ps1` 启动前再次校验 firmware/payload SHA。
- **时间线（`fastboot_v72.log` 47,796 B SHA `6fb16a9d137f7e546daa4aeeed2246095e8aeab45477887cdb8a72e394637a7a`）**：22:39:43.620 开始 → 22:39:49.482 `adb reboot bootloader` exit0 → 22:39:58.207 bootloader（14.587s）→ 22:39:58.491 `fastboot boot` OKAY → 22:40:25.701 `fairlady-uefi` → 22:40:31.223 `stage` OKAY（4.810s，163,840 KB）→ 22:40:31.301 `oem ramdisk` OKAY → 92 份 live-log（001 2.0s 至 092 119.0s）+ 8 张 BMP（2.0/17.0/32.5/48.0/63.5/79.0/95.0/110.0s）→ 22:42:31.581（120.23s）`oem reboot` exit0 → 22:42:44.388（133.05s）Android ADB 回连（transport_id 6）；`rebootSent=True resetSeen=True resetAt=133.0467916 captures=100`，`EXITCODE=0`。
- **日志**：92/92 `panic=0`；末份 header `elapsed=117.896s heartbeat=27960 stage=479 stage_count=1696 fault=8754 stage_label=S6.30 XR 38 2 9 substage=1 label=S6.28 AMFI Q6 launchd_cache_loader 1`。91 行 marker → 21 条唯一事件；`|AB`=0、`|EXS`=0、`rvffffff00`=0。关键首次可见：log_021（backboardd62，elapsed 26.604s）、log_024（SB28，30.205s）、log_026（bb218，33.707s）、log_032（SB236，40.928s）、log_033（bb259，42.129s）、log_034（SB265/runningboardd27，43.335s）、log_037（ReportCrash124/chronod103，46.946s）。
- **持久 journal**：最终 `panic_reason=` 973 字符，原文 `v72/evidence-v72/runtime/v72_exit_journal_final.txt`；完整事件解码见 docs 与 runtime_result。
- **屏幕**：2.0s 早期诊断占位屏 + Apple logo + 底部统计条；17.0s 黑底 Apple logo；32.5s 起中心 spinner + 底部条；48→63.5/63.5→79/79→95s 主区（排除底部 130px）`changed_px=0`，仅底部条变化 472/428/432 px；95→110s 整帧 identical（BMP SHA `ecbd4997…466e1`）；无锁屏/桌面首帧，触控未验证。

## 5. 归档、同步与清理

- VM 真源归档：`docs/2026-12-23-v72-exit-chain-telemetry.zh.md`、`porting.toml`、`HANDOFF.md`、`v72/evidence-v72/runtime/runtime_result.json`（实机版）、`v72/evidence-v72/runtime/{8 JPG,v72_screens_contact.jpg,v72_screen_analysis.json,v72_markers_unique.txt,v72_exit_journal_final.txt}`、`v72/evidence-v72/windows/`（95 文件）、`v72/evidence-v72-windows-120s.zip` 389,415 B SHA `840e6ed07991990fcf0207c8044675add380df6d5c8f61a27e7e4963cf2a9ea7`、`v72/evidence-v72/windows-sha256-v72.txt`、`v72/manifest-v72.json`、`v72/SHA256SUMS-v72.txt`、`v72/final-checks.log`、同步包 `v72/sync-v72-text.tar.gz`。
- `sync-receipt-v72.txt`：`SYNC_SUMMARY ok=8 bad=0 missing_synced_binaries=8`；`sync_package_sha256=c7af15ecc882914ad171eff516be2788dafa57910c06feaee44672d39e031702`（473,625 B）；windows_run_script/firmware/payload matches_expected 均 true。实机证据经 `v72-evidence-bundle.zip` 回传 VM 并核对 SHA。
- 云 Mac 临时草稿 release `494687929` 已 DELETE；临时目录/文件与 tag `v72-transfer-tmp` 清理状态以 manifest/HANDOFF 最终记录为准；不在云 Mac 留 token/敏感信息。

## 6. 下一步（v73 最小动作）

1. **先静态**：映射 backboardd `pc 0x24c8a81d0 / lr 0x1fc82d7dc` 到具体符号/调用点，并结合 `WIC backbo<pid> f40000083 e0 k0` 前置 trace 查询其含义；对 backboardd abort 前增加不依赖 stderr 的调用栈/异常/mach exception 遥测（继续保留 2048B 环并核实为空原因）。
2. 静态分析 launchd 1 `pc 0x24c8a3404 / lr 0x24c8b659c` 的 kill 路径（向 SB265/runningboardd27 SIGTERM 及向 ReportCrash/chronod SIGKILL），确认是否 shutdown/watchdog 级联，必要时记录 job 退出状态与连续崩溃计数。
3. 最小修复后云 Mac 本地构建 + 全门禁，最多一次 v73 RAM-only 实机；目标先让 SpringBoard/backboardd/runningboardd 稳定存活并刷出真实首帧。SpringBoard exit255 仅在复现时由 `|EXS` 捕获。
4. 仍不写 UFS/GPT/unixnu/NVRAM、不 flash/erase、不持久化 set_active、不改 PE32、不绕门禁、不触发 Actions、不重复跑 v72/v71。

## 7. 硬约束

- 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档。
- 每轮先静态核对+本地构建/静态门禁通过，再做最多一次 RAM-only 实机；未实机前不写“已进桌面/触控可用”；不触发 GitHub Actions 队列。
- 自动暂停条件：需要用户物理强重启、插机、进 bootloader、拍屏；需要改 GPT/写 UFS/重写 unixnu/持久化 `set_active`；需要改 PE32/绕门禁/伪造资格；已进入真实锁屏/桌面需目视确认。

## 8. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-23-v72-exit-chain-telemetry.zh.md`；配置记录：`porting.toml`、`HANDOFF.md`。
- 构建：`v72/kernel-v72.macho`、`v72/kernel-v72.json`、`v72/Mu-fairlady-payload-v72.img`、`v72/payload-v72.json`、`v72/verify-v72.log`、`v72/panic-entry-v72.log`、`v72/payload-build.log`、`v72/static-checks.log`。
- 实机证据：`v72/evidence-v72/runtime/runtime_result.json`、`v72/evidence-v72/runtime/v72_exit_journal_final.txt`、`v72/evidence-v72/runtime/{8 JPG,v72_screens_contact.jpg,v72_screen_analysis.json,v72_markers_unique.txt}`、`v72/evidence-v72/windows/`（92 logs + fastboot + run-v72.ps1 + sync receipt）、`v72/evidence-v72-windows-120s.zip`。
- 补丁/脚本：`xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch`、`tools/build-fairlady-xnu12377.sh`、`v72/evidence-v72/windows/run-v72.ps1`。
- 云 Mac：`chuzu@100.86.50.50`，`/Users/chuzu/fairlady-v72`、`/Users/chuzu/fairlady-v72-out`、`~/v72-artifacts.tar.gz`、`~/v72-xfer`、`~/v72-diagfont.tar.gz`；临时草稿 release `494687929`。
