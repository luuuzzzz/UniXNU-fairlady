# v58 进程 spawn/exit 生命周期遥测与 Data 挂载持久状态码

## 结论

v57 实机已确认 launchd_cache_loader 的 AMFI selector6 trust-catalogue 查询命中（`S6.28 AMFI Q6 launchd_cache_loader 1`）且 120s 无 panic，但最终 stage ring 被 252 条 dyld 探针占满，无法看到 `/private/var` 挂载 errno，也看不到 launchd 后续拉起/退出了哪些服务。v58 只做可观测性增强：在 `posix_spawn` 记录子进程 pid、目标 basename 与错误码，在 `proc_prepareexit` 记录退出 pid、wait status、进程名与 exit_reason namespace/code，并把 Data 挂载结果写入不随后续 substage_label 覆盖的数值字段 `substage`。不改 GPT/UFS、不改厂商 PE32、不改资格门禁。

## 修改文件

- `xnu12377/files/osfmk/console/fairlady_early_screen.c`：新增 `fairlady_live_set_substage_code()`（写 mailbox `substage` 数值并 commit）与 `fairlady_live_trace_stage()`（仅写 live mailbox stage ring/label，不重绘早期屏幕诊断层）。
- `xnu12377/patches/0021-fairlady-v58-proc-lifecycle-trace.patch`：
  - `bsd/kern/kern_exec.c`：`posix_spawn` 入口用 `copyinstr` 抓取目标路径（160B），在尾部清理前记录 `S6.29 SP <pid> <basename...>`（error=0，stage 660）或 `S6.29 SPF <pid> <errno> <basename...>`（stage 661）；`fairlady_v54_prepare_owner_data` 成功写 `substage=1`，失败写 `substage=2+errno`（早期 seed 失败分支同样写入）。
  - `bsd/kern/kern_exit.c`：`proc_prepareexit` 在 critical-exit 处理前记录 `S6.30 EX <pid> <rv_hex> <name...>`（stage 662）；若 `PROC_HAS_EXITREASON`，追加 `S6.30 XR <pid> <ns> <code_hex>`（stage 663）。
- `.github/workflows/xnu.yml`、`tools/build-fairlady-xnu12377.sh`：加入 patch 0021、early_screen 辅助函数与 built-tree 静态检查。

## 静态核对

- `posix_spawn` 尾部日志位于 `proc_rele(p)`/`kfree_type(__spawn_data)` 之前，避免使用已释放的 proc 指针；`p` 在 fork1/cloneproc 成功路径指向子进程，失败路径回退为父进程 pid。
- `copyinstr` 失败时以 NUL 截断本地路径缓冲，不向日志输出未初始化栈内容。
- `proc_prepareexit` 日志位于 `proc_handle_critical_exit()` 之前，critical-exit panic 前也能把退出原因写入 mailbox。
- mailbox ABI 未改大小/版本；仅写既有 `substage` 字段与 48-entry ring。
- 本地校验：TOML/YAML 解析、`bash -n`、`validate_fairlady_config.py`、`test-adt.py`、`test-upstream.py`。

## 构建

- 提交 `ba71208adb9b4880f6c2db3b2227ea5cadfebe3a` 已推送 `fork bringup/m0-build-chain`；XNU Actions run `50940911409`（workflow_dispatch，head `ba71208a`）2026-12-22T01:03:09Z 开始并 success。
- artifact `fairlady-xnu-82` id `17499825100`，235,900,459 B，digest `ef5377e1c0f1746b639c52b0f370416d453fa49bec4a4942c754ee048987287c`；解包 `v58/kernel-v58.macho` 138,766,784 B SHA-256 `bcbb173f309432e582ecd44479536cc07c0523cca64c95790a926d9328b0af4d`，含 `fairlady_live_trace_stage`、`fairlady_live_set_substage_code`、`S6.29 SP/SPF`、`S6.30 EX/XR`。
- payload 180 MiB `v58/Mu-fairlady-payload-v58.img` 188,743,680 B SHA-256 `e4b55e4379d9329977abfcf054b79d793fcac7561dae2244d5fe0a36a83723eb`；manifest `v58/payload-v58.json` SHA-256 `e2f22f82396749c8c5425022cddf491df3a53aa21468f9e1beea9c6ae7ccc4be`；`verify-v38-final-payload.py` PASS（`verified:true`，ADT 11604 B SHA-256 `bd35af24a411e6a76fe3a261fac8574617c0a1bf626bd051e3b3883ec2767a8b`）；固件 `v58/Mu-fairlady-v58.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`；run 脚本 `v58/run-v58.ps1` 11887 B SHA-256 `36af5fe4152fbccb673cd7f20053aa82460ee0f4faa5b94cc0c5a0a39a510262`。

## 实机结果

- 2026-12-22 09:29:56.956–09:32:58.179 Asia/Shanghai，Windows 主机执行 `run-v58.ps1`，严格 RAM-only：`fastboot boot v58` → `fairlady-uefi` → `fastboot stage payload`（OKAY 5.291s）→ `oem ramdisk`（OKAY 0.035s），未 flash/erase/GPT 改写/重写 unixnu/set_active。
- 120s 观察窗口：91 份 live-log（2.02s–118.8s），8 张 1216×2640 BMP 截屏，总 captures=99，`panic_logs=0`、无 PANIC；最终 `v58_live_log_091_118p8s.txt`：`owner=1 heartbeat=60214 stage=662 stage_count=1387 panic=0 fault=19608 banner=0`、`screen_ready=1 fb=1216x2640 row=4864 elapsed=117.756s`、`stage_label=S6.30 EX 304 0 xpcproxy`、`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`、`panic_reason` 为空；fault `hk=19608 vf_ok=12347 vf_fail=2 fast_ok=7259 recover_ok=0`。
- **Data 挂载直接证据**：log002（3.8s）起 `substage=1` 并持续到最终日志，按 v58 编码（成功=1，失败=2+errno）直接证明 `/private/var` OwnerData 挂载成功；AMFI selector6 `S6.28 AMFI Q6 launchd_cache_loader 1` 保持命中。
- **用户态进程链**：全日志重建 852 条 ring 事件、291 个唯一 spawn pid、281 个 exit pid、21 条 `XR`；早期 `SP 2 fsck→EX 2 0`、`SP 3 mount→EX 3 0`、`SP 4 init_data_protect→EX 4 0`，随后 xpcproxy 大量拉起基础服务（cfprefsd、usermanagerd、runningboardd、backboardd、PosterBoard、amfid、securityd、tccd、lockdownd、IOMFB_FDR_Loader 等）。`EX <pid> 0 xpcproxy` 是 xpcproxy/SETEXEC 交接的正常旧进程退出，不代表目标服务死亡。
- **关键阻塞：SpringBoard 启动即 SIGTRAP**：首个 pid27 在约 5.4s 退出（未见完整 SP），pid114（9.282s→9.288s）、pid157（15.081s→15.101s）、pid179（20.458s→20.460s）、pid199、pid208、pid211、pid215、pid217、pid221、pid223、pid225、pid228、pid233（93.105s→93.108s）每隔约 5s 反复 spawn→exit，均为 `EX <pid> 5 SpringBoard` + `S6.30 XR <pid> 2 5`（OS_REASON_SIGNAL，subcode 5=SIGTRAP），存活仅 2–28ms。`contextstore` pid59/277 也偶发同型 SIGTRAP；`IOMFB_FDR_Loader` pid94 rv=100；`KonaSynthesizer` 等 rv=9 ns=7；SPF 仅 pid6 HorizonSet/pid9 snapshotto errno 2。
- **显示/触控未验收**：8 份 BMP/JPG 目视仍为黑底苹果标 + 白色进度条，底部 `V31 LOGO MODE S6.45 S6.27 SIGS_OK` 与诊断行 `HK=17977 VFOK=11894 VFFL=2 VFR=0 FAST=6391 REC=0 FE=17977 PAN=0`，并非真实锁屏/SpringBoard；无 IOMobileFramebuffer/BackBoard/GPU 正式显示交接，触控未验证。
- `oem reboot` 后 132.89s 观测到 Android ADB 恢复（serial `3B164G01TZH00000`，Flyme，transport_id=21），`resetSeen=true`。

## 归档

- `v58/evidence-v58/raw/` 保存原始 102 文件（91 live-log + 8 BMP + console/fastboot/run 脚本）及生成的 8 张 JPG 预览；`runtime_result.json` SHA-256 `4a7768b8c988f436e493e448d2eeaaaa2c9d826cf07a9ef4d3c17170aa50def9`；`v58-runtime-manifest.csv` SHA-256 `71ce78b0feb58b6226f04911a21cacd28a5f29237d8b3b2f17cd529587b8b1df`；`v58-evidence-runtime.zip` 498,361 B SHA-256 `06bc242c00e06a9d6948311b9ddc6af71a24673dab506135640f0e55ca0ad5b8`。

## 边界

- v58 已确认 Data 挂载成功与基础 launchd/XPC 守护进程链，但 SpringBoard 在启动早期以 SIGTRAP 反复死亡，尚无直接日志给出致命断言文本/原因（v58 未捕获 stderr、未记录 EL0 BRK 的 PC/LR）；不得声称正式显示、锁屏/桌面或触控可用。下一轮 v59 只增加 SpringBoard stderr/BRK 诊断，不改变门禁/GPT/UFS。
