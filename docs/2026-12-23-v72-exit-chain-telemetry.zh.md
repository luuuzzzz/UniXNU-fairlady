# v72：退出链遥测最小修复、云 Mac 本地构建与 payload 校验（2026-12-23）

## 1. 当前阶段与假设（阶段 A）

- **阶段 A（RunningBoard / SpringBoard / backboardd 退出链）**。v71 已观测：SpringBoard 27/260 被 RunningBoard 以 `rv9 ns15 c0 f5`（SIGKILL，`OS_REASON_RUNNINGBOARD`）终止；SpringBoard 286 正常退出 255；runningboardd 28 被 SIGTERM（`rvf ns2 cf f0`）；backboardd 62/234/281 SIGABRT（`rv6 ns2 c6 f0`，stderr 槽为空）；chronod 101 / ReportCrash 133 +52.5s SIGKILL；屏幕仍为 Apple logo→静态 spinner，未进锁屏/桌面，触控未验证。
- **v72 假设**：v71 的 192B per-pid stderr 槽不足以看到 backboardd/SIGABRT 的异常文本；exit journal 只记录 `proc_prepareexit` 的 wait status + os_reason 头，缺少发送者 PID/名称、`EXIT_REASON_USER_DESC`/`USER_PAYLOAD` 文本以及 `exit()` 系统调用发生时的 PC/LR。v72 只加最小只读遥测，不改 UI 逻辑、不改门禁、不改资格文件：
  1. 将关键进程（SpringBoard/backboardd/runningboardd/launchd/watchdogd/chronod/ReportCrash）的 per-pid stderr 滚动槽从 192B 扩到 **2048B**（保留最后 2047B，8 slots），每次 `write`/`writev` 最多 copyin 512B，丢弃 `objc[` 开头重复类警告的写入；
  2. 在 `terminate_with_payload_internal`、`abort_with_payload_internal`、`psignal_internal`（SIGKILL 默认/default_kill 分支，持 `proc_lock`/`sigout_locked`）记录 `|TM/|AB/|SG` 事件，解析 kcdata 的 `KCDATA_TYPE_PID`/`PROCNAME`/`USER_DESC`/`USER_PAYLOAD` 以恢复 sender PID/name 与 RunningBoard assertion payload 文本；记录 caller/target、signum、os_reason namespace/code/flags、当前线程用户态 PC/LR；
  3. 在 `exit()` 进入 `exit1` 前记录 `|EXS <name> <pid> st<status> pc<hex> lr<hex>`（仅 status != 0），并在 `|EX` 行追加 `xh<hex>`、reason 解析结果与完整 `[st<len>:<tail>]` stderr（最长 896B 行，持久 journal 旋转保留 1024B）；
  4. 不跳过/弱化任何既有 fail-closed 门禁；修正 v59 gate 对 `writev` 多 iovec 循环的新形式检查（仍 fail-closed），并增加 0034 防半应用/apply/source marker 断言。

## 2. 静态反汇编 / 退出链结论

- **XNU 内核内终止路径（静态）**：`terminate_with_payload_internal`（`bsd/kern/kern_sig.c`）通过 `build_userspace_exit_reason` 生成 kcdata `EXIT_REASON_USER_DESC(0x1002)`/`EXIT_REASON_USER_PAYLOAD(0x1003)`；`psignal_internal` 的 `build_signal_reason` kcdata 含 `KCDATA_TYPE_PID(0x36)`/`PROCNAME(0x37)` 可还原 sender；`abort_with_payload_internal`（`kern_exit.c`）以 SIGABRT 投递用户命名空间 reason；`exit()` 可在 `exit1` 前抓 exit syscall PC/LR。v72 的 `TM`/`AB`/`SG`/`EXS` 即对应这些分支。
- **用户态静态核查（v71 已提取 `/tmp/v72bin/{SpringBoard,runningboardd,backboardd,launchd}`）**：RunningBoard 含 `_terminate_with_reason` 导入及 assertion 超时/owner exit/launchd spawn 日志字符串；backboardd 有 `_abort_with_reason`（`__auth_stubs` 调用点 `0x10002f570`，`you may not link <%s> into backboardd`，对应 `OS_REASON_GUARD=23` ns23 路径）、`___assert_rtn` 调用点 `0x1000071a8`（`BKHIDDirectTouchEventProcessor.mm` displayInfo displayUUID）、`0x10000f3cc` / `0x100013aa4`（`BKDirectTouchState.mm` pathCollectionEvent/行 0x98f/0x875）以及 `_os_log_fault_impl`；libsystem `abort_with_reason` 走 `__abort_with_payload`+`brk #1`，`abort()` 走 raise SIGABRT。v71 backboardd 记 `ns2`，说明是普通 SIGABRT 路径而非 GUARD(ns23) 路径，疑似 `___assert_rtn`/dispatch/ObjC fatal，需 v72 遥测确认。
- **v72 预期可回答**：`|TM` 的 `C<caller> <pid>` 与 `sn=/sd=/pkN=` 是否给出 RunningBoard 向 SpringBoard 27/260 的 SIGKILL caller 与 assertion desc/payload；`|SG` 的 `C/sp/sn/sd/pc/lr` 给出 runningboardd 28 SIGTERM sender；`|AB` 是否命中（ns23 GUARD 路径）或仅普通 SIGABRT；`|EXS` 是否给出 SpringBoard 286 exit 255 的 syscall PC/LR；2048B stderr 是否捕到 backboardd SIGABRT 前的 fatal/assert 文本。**这些均未经 v72 实机证实，不能提前写成结论。**

## 3. 修改文件与门禁（VM 真源）

- `xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch`：575 行，18,891 B，SHA-256 `7d25278776fcaf8998651c5353d2bd6b00f404899a78c621fc363a8bd47fdd75`。修改 `bsd/kern/kern_exec.c`（`FAIRLADY_V72_SLOTS 8`、`MSG 2048`、`CHUNK 512`、`LINE 896`、滚动 stderr、journal 旋转、reason 解析、`TM/AB/SG/EXS`、`EX` 扩展）、`bsd/kern/kern_exit.c`、`bsd/kern/kern_sig.c`、`osfmk/arm64/status.c`（`fairlady_v72_user_lr(thread_t)`）；`kern_exec.c` 增加 `extern mach_vm_address_t machine_thread_pc(thread_t thread);`，`kern_exit.c` 早置原型改为 `struct os_reason *reason`。
- `tools/build-fairlady-xnu12377.sh`：SHA-256 `f3d91a7967ef47b945253702e1bb47d5c444c7eab3b79de4183d869e2c4d7623`；增加 0034 apply/source marker 门禁，并将 v59 gate 从旧的 `iovp[0].iov_base` 单行检查最小更新为检查 `fairlady_v59_trace_write(p, fd,`、`iovp[fairlady_i].iov_base`、`iovp[fairlady_i].iov_len`、`int fairlady_n = (iovcnt > 8) ? 8 : iovcnt;`（仍 fail-closed，非弱化）。
- 未改厂商 PE32、未手改 `kernel.json`/`payload.json` 资格、未 push origin、未触发 GitHub Actions；`.github/workflows/xnu.yml` 未改（本轮云 Mac 本地构建）。

## 4. 构建环境、产物与 SHA-256

| 项 | 结果 |
| --- | --- |
| 构建环境 | 云 Mac `fairlady-m4`（Tailscale `chuzu@100.86.50.50`，M4 16GB，macOS 27.2.1 Build 26B131，Xcode 27.2，完整 iPhoneOS27.2 SDK，Homebrew `/opt/homebrew`）；本地构建，未触发 GitHub Actions |
| 构建/门禁 | 云 Mac 本地 `tools/build-fairlady-xnu12377.sh` 真实编译成功（`build4.log` 无 error/BLOCKED；此前 `build.log`/`build2.log`/`build3.log` 保留为失败记录）；首次编译曾报 `machine_thread_pc` 未声明与 `kern_exit.c` `os_reason_t` 未定义，已在 0034 修正并重生成补丁；`verify-payload` 通过；`panic-entry.py` 首次因云 Mac 选择性仓库缺 `DiagFont.h` 失败，补齐 `drivers/DarwinBoot/DarwinBootPkg/Driver/DiagFont.h` 后通过（`PASS: real XNU panic/with_options/with_data wrappers, native va_list, early common hook and inactive fallback`） |
| kernel | `v72/kernel-v72.macho` **139,156,776 B**，SHA-256 `f94a893082d80308d4b8cb5a744d0eeb1c57bbfd4cc547bf81df69b7289af438` |
| kernel.json | `v72/kernel-v72.json` 15,317 B，SHA-256 `a02203e5c3f3ce3315642cebd2d69b3cdf15f9e82d0db7a6b84af6c4c4865773`；原样生成：`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`、`images_modified=false`、`source_inputs_modified=false`；`checks.runtime_qualified` 全 true（原样） |
| payload | `v72/Mu-fairlady-payload-v72.img` **167,772,160 B（160 MiB）**，SHA-256 `d4e67d021d261192c477dddcb75e8d787aec10e56bfe7d0c7943853b5a175701`；`v72/payload-v72.json` 2,115 B SHA-256 `cc25345d8a3628a094d3ffeb2543a41ddf842531837a8c901bd7bff21722f9e0`；`v72/verify-v72.log` 1,438 B SHA-256 `bf361db7e055ca29a1a0f47cab0515480fb38ccfdb260732b36ef98cc52de550`，`verified: true` |
| payload 组成 | `content_bytes=140,469,339`；kernel 139,156,776 B；ADT 16,644 B SHA-256 `6dfcc94783b0d4a8048904484766bc37baccd3f9e83dd85e335124f926942bc2`（`make-fairlady-adt.py` 每次用新 64B random-seed 生成，故与 v71 ADT hash 不同；root-matching XML 仍为 SHA-256 `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`）；trustcache 89,080 B SHA-256 `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`（与 v71 相同）；ramdisk 1,085,568 B SHA-256 `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed）；`unixnu.toml` SHA-256 `3822814301049ad3453a08fe82218706695c9e8989aa7e29b10bf94e6b43e171`；kernel args 沿用 v71：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460` |
| 固件与脚本 | `v72/Mu-fairlady-v72.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v71/v70 字节一致，仅文件名换为 v72）；`v72/run-v72.ps1` 11,886 B（payload guard 已更新为 `d4e67d02…5701`，流程与 v71 相同：fastboot boot 固件→fairlady-uefi→stage payload→oem ramdisk→120s 轮询 live-log/screenshot→oem reboot） |
| 静态核对 | `v72/static-checks.log`：`strings` 命中 `T%s %d C%s %d sg%d`×1、` pc%llx lr%llx`×2、`|EXS %s %d st%d pc%llx lr%llx`×1、`|EX %s %d rv%x xh%x ns%u c%llx f%llx`×1、`fairlady_v59_trace_write`×1、`fairlady_v71_msgs`×1、`W%x.%d.%u %s`×1；`kernel.json` 资格原样通过；`verify-v72.log` verified true；`panic-entry= PASS` |
| 传输 | 云 Mac→VM 通过临时 fork 草稿 release `494687929`（tag `v72-transfer-tmp`）上传 `v72-artifacts.tar.gz` 237,266,322 B SHA-256 `08e8e97709d4f5e6f22afc9feeb4f8179d2771ee7f0aba17688a93dd027f76c7`，VM 核对 SHA-256 一致后解包到 `v72/`；payload 再由 VM 上传 CDN 下载到 Windows，Windows SHA-256 核对为 `d4e67d02…5701`。临时草稿 release 与云 Mac 传输临时文件按规则清理（见 §6） |

## 5. 实机结果（未实机：设备未连接）

- **本段未执行 v72 实机**：2026-12-23 22:33–22:35 CST 在 Windows `LULUZ` 执行 `adb devices -l` 为空，`fastboot devices` 为空，`Get-PnpDevice -PresentOnly` 未发现 `VID_22D9`/OnePlus/Android 设备；旧的 `adb.exe` 进程（PID 13092，20:50 启动）仍在但无设备。设备当前未通过 USB 暴露给 Windows，不能执行 `run-v72.ps1`，也不能推断任何 v72 实机结果。
- **未实机前不写“已进锁屏/桌面/触控可用”**；v72 仍停在阶段 A 的静态实现 + 本地构建 + payload 校验完成，等待设备重新连接并出现在 `adb devices`（Flyme 12.7，序列号应为 `3B164G01TZH00000`）后，再做**最多一次** RAM-only 实机（`v72/run-v72.ps1`），按固定格式归档 live-log/屏幕/退出链结果。
- v72 当前没有 `evidence-v72/runtime` 实机证据；`v72/evidence-v72/runtime/runtime_result.json` 明确记录 `device_runtime_tested=false`、`run_status=paused_phone_not_connected`，不伪造结果。

## 6. 当前阻塞点与下一最小动作

- **阻塞点**：Windows 设备 `LULUZ` 未检测到手机 USB/ADB/fastboot；需要用户重新插好数据线，确认手机回 Flyme 12.7 且 ADB 可用（`adb devices -l` 显示 `3B164G01TZH00000`）。
- **下一最小动作**：待设备连接后校验 `v72/run-v72.ps1` 的固件/payload SHA guard（已预检 payload `d4e67d02…5701`、firmware `2de26c5d…0f13d0`），执行唯一一次 RAM-only 实机；观察 `|TM/|AB/|SG/|EXS/|EX`、2KB stderr 与屏幕帧；到点 `oem reboot` 后核对回 Android ADB；将 93+ live-log、截图、退出链结论归档并回传 VM/Windows。

## 7. Git / 同步 / 清理状态

- VM 真源：`/home/user/build/unixnu-fairlady`，分支 `bringup/m0-build-chain`，基线 `f46dbae`；v72 修改（0034 patch、build 脚本、docs/porting/HANDOFF/runtime_result/manifest/SHA256SUMS）在 v72 轮提交（不 push origin、不触发 Actions）。大文件不入 Git。
- 双端 SHA-256 校验：VM `v72/` 与 Windows `...\new-chat-2\v72\` 的 kernel/payload/log/脚本逐文件核对；同步回执见 `v72/sync-receipt-v72.txt`（最终值见 manifest）。
- 云 Mac 临时目录/草稿 release 清理状态见 HANDOFF v72 记录与 manifest；不在云 Mac 留 token/敏感信息。

## 8. 是否需要用户操作

- **需要用户操作**：请把 OnePlus 15T fairlady 重新用数据线连接到 Windows（`LULUZ`），确认已回到 Flyme 12.7 且 `adb devices -l` 可见序列号 `3B164G01TZH00000`；连接后回复继续即可，我会立即执行 v72 唯一一次 RAM-only 实机并归档结果。默认不授权/不执行任何 GPT/UFS/unixnu/NVRAM 写盘或 flash/erase。