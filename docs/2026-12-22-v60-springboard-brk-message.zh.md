# v60 SpringBoard BRK 寄存器与 x0 断言文本抓取（一次性 ring dump 未命中）

## 结论

v59 将 SpringBoard/contextstore SIGTRAP 定位到 FrontBoardServices `FBSDisplayMode` 的 `brk #0`（静态 VA `0x1a473ed60`），但 stderr hook 无输出、断言正文未知。v60 在用户 BRK 处理路径收集 x0–x7/x19–x22/x28/fp/sp，并尝试对 SpringBoard/contextstore 首次 BRK 读取 x0 指向的 C 字符串，按 40 字符切片写入 stage 667/668 ring 与寄存器日志。实机确认 v60 BRK 点仍在同一 FBSDisplayMode 断言且 120s 无 panic，但 94 份日志中 stage 667/668 共 0 条：helper 运行期未写入任何 ring 条目；二进制内 helper/调用点/字符串与 payload kernel SHA 均已静态确认一致，原因仍待 v61 取证。

## 修改文件

- `xnu12377/patches/0023-fairlady-v60-brk-message.patch`：`bsd/kern/kern_exec.c` 新增 `fairlady_v60_trace_brk(p, esr, pc, regs)`，仅对 `proc_best_name` 前缀 `SpringBoard`/`contextstore` 且 `fairlady_v60_detail_done` 原子交换首次触发时写 stage 667 `H0 %x %x %llx` / `X0..X7` / `S0`，并对 `regs[0]` 做 `copyinstr`（256B）清洗后写 stage 668 `M0..M6`（每块 40 字符）；`osfmk/arm64/sleh.c` 在 `handle_user_breakpoint` 收集 `fairlady_regs[16]`（x0–x7、x19–x22、x28、fp、sp）并调用 helper；保留 v59 B1/B2/W 日志，不改 mailbox ABI。
- `tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml`：加入 patch 0023 apply/静态检查与 built-tree markers。

## 静态核对

- 对 `v60/kernel-v60.macho` 反汇编确认：`_fairlady_v60_trace_brk` 存在；`_handle_user_breakpoint` 在 `bl _fairlady_v59_trace_brk` 之后加载 x2=pc 并 `bl _fairlady_v60_trace_brk`；helper 内包含 `SpringBoard`（`0xfffffff0070aef03`）/`contextstore`（`0xfffffff007115050`）字符串、`fairlady_v60_detail_done`（`__DATA,__bss` 偏移 `0x12b9c18`）原子交换、`snprintf` 与 `copyinstr` 调用。
- `fairlady_v60_detail_done` 位于 BSS，固件加载窗口 `Kernel.Base=0xfffffff007004000`、`Kernel.End=0xfffffff0103bc000` 覆盖该地址且加载前 `ZeroMem(Address, Used)`；payload 内 kernel SHA 与 `v60/kernel-v60.macho` 一致，排除错包/地址未映射。
- FBSDisplayMode 参数约束静态补充：`validityCheck==3` 直接跳过校验；否则检查 width/height（x2/x3）非 -1/0、refreshRate（x4）非 -1、`x27==x0` 类检查、scale（d0/d1，d9>=0、d8>0）、gamut<2、hdr<3、rotation<4；Description 格式串位于 `0x1a47f1d05..0x1a47f1daa`。

## 构建

- commit `bcdcd1cf7af3d16f73331e4b44be724c4616fec9`，CI run `50958736635`（xnu.yml，head `bcdcd1c`，2026-12-22T03:17:37Z 完成）success，artifact `fairlady-xnu-85` id `17507100587`，235,903,813 B，digest `sha256:72312fd20f557d6cf1864c4257872e83f7e33d83b7fa299fd33c3cfb7d61ddd5`。
- `v60/kernel-v60.macho` 138,767,064 B SHA-256 `48b4d7a7e2300a6aee02b19c0930e85d5ba47067885fa56baaf479a3a261fd95`（含 `fairlady_v60_trace_brk`、`H0 %x %x %llx`、`S0 %llx e=%d n=%u`、`M%u %s`）；`v60/Mu-fairlady-payload-v60.img` 167,772,160 B SHA-256 `be83da8fe4afa2d42ce9346b538aeff15cfaa8686317c78d8d002f36e96a712e`；`v60/payload-v60.json` SHA-256 `e9e2a109754d77e18f12e6a727484daa13133ec4071467c2e06a02c62c8f464e`；ADT SHA-256 `d6501ea6d2f651a15da309b103eb3ba0c413362992cf6cf21512f1f9856c57a9`；`verify-v38-final-payload.py` PASS（`verified:true`）；固件 `v60/Mu-fairlady-v60.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。

## 实机结果（RAM-only）

- 2026-12-22 11:20:52.243–11:23:53.510 Asia/Shanghai，Windows `run-v60.ps1`（payload pin 修正为 `be83...` 后）执行：ADB serial `3B164G01TZH00000` → `adb reboot bootloader` 8.8s 见 bootloader → `fastboot boot v60` 0.260s → `fairlady-uefi` 27.2s → `fastboot stage payload` 4.790s → `oem ramdisk` 0.035s；未 flash/erase/GPT/UFS 写入。首跑因脚本沿用旧 payload SHA 立即 ABORT，未重启设备，abort 日志另存 `console-v60-abort1.log`/`fastboot_v60-abort1.log`。
- 120s 窗口捕获 102 项：94 份 live-log（2.0s–119.4s）、8 张 1216×2640 BMP；120.06s `oem reboot`，133.4090966s 观测 Flyme ADB 恢复（transport_id=2），`rebootSent=True resetSeen=True`。
- 最终 `v60_live_log_094_119p4s.txt`：`owner=1 heartbeat=47386 stage=645 stage_count=1601 panic=0 fault=15261 banner=0`、`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.251s`、`stage_label=S6.30 XR 345 2 5`、`substage=1`、`panic_reason=` 空；fault `hk=15261 vf_ok=10967 vf_fail=12 fast_ok=4282 recover_ok=0`。
- **BRK 现场**：按 seq 去重后保留 ring 中 22 对 B1/B2，全部 ESR `f2000000`、PC=LR=`1b12a6d60`（运行时 slide 与 v59 不同，静态 VA 仍为 `0x1a473ed60` FBSDisplayMode 断言点）；其中 SpringBoard 13 次、contextstore（`cont`）9 次，首次 `#755/#756` 在 8.615s pid 75，随后约每 5s 新 pid（164、191、…、0x159）重试；所有 94 份日志搜索 `stage=667|stage=668` 0 命中，v60 B1 之后紧接 SP/EX/XR，seq 连续无额外条目。
- **观察**：v59/v60 均证明 BRK#0 触发时 v60 helper 未写 ring，且 v59 stderr hook 也无效；v60 实机未增加新的 panic 或显示交接，8 对 BMP/JPG 仍为 `V31 LOGO MODE S6.45 S6.27 SIGS_OK` 苹果标+进度条（`PAN=0`），非真实锁屏/SpringBoard，触控未验证。

## 归档

- Windows 原始 105 文件（94 live-log + 8 BMP + console/fastboot/run）打包后回传 VM，解压到 `v60/evidence-v60/raw/v60/`，并生成 8 张 JPG 预览（共 113 文件）；`v60/run-v60.ps1` 同步为 Windows 修正 pin 版本（SHA-256 `ec9b65865343837ac87dcf768f7fa8e162ec8f6135c72892551ba33360aacf3c`）。
- `runtime_result.json` SHA-256 `4d5793344cda10276ae7be588e15f65be278b8a22364b6b14424aff7804dcd81`；`v60-runtime-manifest.csv` SHA-256 `32241b5380946b6f4808402c1fce786cbd777a767c062e77757c509893990266`；`v60-evidence-runtime.zip` 677,497 B SHA-256 `1e4b148cfc4c1ea9aa20e52fd9783379b99b320c84994376511aced53945d7cc`。

## 边界

- v60 只做诊断，不修改断言本身；v60 helper 零输出原因未确认（进程名过滤、原子标记状态或其他），断言参数与正文仍未读出。下一轮 v61 改为无进程名过滤、无一次性原子门的 `V61BRK` 持久 note（写 mailbox 1024B `panic_reason`，每轮 UEFI live-log 打印），并记录 `v60done` 与进程名，继续静态核验后再做一轮 RAM-only 实机；不重复改 GPT/写 UFS、不绕过门禁。