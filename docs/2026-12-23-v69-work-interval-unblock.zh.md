# v69：授予 PRIV_WORK_INTERVAL 并软失败 CA_CLIENT work interval + RAM-only 实机归档（2026-12-23）

## 阶段与假设

- 当前阶段：阶段 B（真实 UI 与基础用户态稳定）。v68 已消除 v67 的 `FBSDisplayMode cannot be configured as requested (1206x2622/0)` 断言，但 SpringBoard/backboardd/chronod 仍早退；屏幕是黑底白色 spinner（v68）或静态 Apple logo（v69），**均不是锁屏/桌面，触控未验证**。
- v69 假设：iOS 26.6.2 用户态 UIKit/CoreAnimation 把 work interval 创建失败（`PRIV_WORK_INTERVAL` 被拒，或 `CA_CLIENT` 因非 app task/重复创建被硬拒）视为编程错误并 abort（参考实现原文 “Failed to create work interval”）。v68 的 backboardd/SpringBoard 早退至少部分可由该路径解释；本轮先最小消除该硬失败并加只读遥测，再由最多一次官方载荷 RAM-only 实机检验。

## 静态定位（匹配版 xnu-12377.121.6 源码）

1. `bsd/kern/kern_priv.c::priv_check_cred()`：先 `mac_priv_check`，再判断 uid==0，最后 `mac_priv_grant`；无 `PRIV_WORK_INTERVAL` 特判。SpringBoard/backboardd/chronod 非 root，且 fairlady 的 MAC/私权策略未授予该 priv，`work_interval_ctl(CREATE2)` 返回 `EPERM`。
2. `bsd/kern/sys_work_interval.c::work_interval_ctl()`：`WORK_INTERVAL_OPERATION_CREATE2` copyin 后立刻 `priv_check_cred(..., PRIV_WORK_INTERVAL, 0)`，失败直接返回错误；`kern_work_interval_create()` 返回 `KERN_FAILURE` 被转成 `EALREADY`，其他非成功（含 `KERN_NOT_SUPPORTED`）被转成 `EINVAL`。
3. `osfmk/kern/work_interval.c::kern_work_interval_create()`：`WORK_INTERVAL_TYPE_CA_CLIENT` 分支非 macOS 构建中，`!task_is_app()` 直接 `return KERN_NOT_SUPPORTED`；`task_set_ca_client_wi(creating_task, true)==false` 直接 `return KERN_FAILURE`。`WORK_INTERVAL_FLAG_IGNORED` 定义于 `bsd/sys/work_interval.h`（0x20），可让创建返回成功但被忽略。
4. 参考仓 `ref-dataalive/xnu/patches/0064-sweet-priv-work-interval.patch`、`HackiOS-Ace5-lab` 的 `minisandbox_priv_grant()`、上游 cache 的 `native-priv-work-interval.patch` 与 `native-work-interval-soft-fail.patch` 均采用同类最小修复；v68 前本仓该路径 grep 全 0 命中。

## v69 最小修改与门禁

- `xnu12377/patches/0030-fairlady-v69-work-interval.patch`（135 行，4,676 B，SHA-256 `659f4ce9c44ac0b325c0a992e43b45879028922c96747f3a95c1ca4440ef5cd3`，已 rebase 到 annibale 92 补丁基线）：
  - `bsd/kern/kern_priv.c::priv_check_cred()`：在 MAC 策略前仅对 `PRIV_WORK_INTERVAL` 返回 0，其余权限/MAC 检查不变。
  - `osfmk/kern/work_interval.c::kern_work_interval_create()`：非 app CA_CLIENT 与第二次 `task_set_ca_client_wi()` 失败均改为 `create_flags |= WORK_INTERVAL_FLAG_IGNORED` 后继续创建；保留原有 app CA_CLIENT 分支。
  - `bsd/kern/sys_work_interval.c`：只读遥测，不改变返回值；`fairlady_early_log_event(669U, ...)` 记录 `SpringBoard`/`backboardd`/`chronod` 或任意错误，标签 `WI<phase> <name6><pid> f<flags> e<err> k<kret>`（≤31 B，不编码到早期屏幕）。其中 `f` 是调用方输入 `wicp_create_flags`，不是内部 OR 后的 ignored 位。
- `tools/build-fairlady-xnu12377.sh` 与 `.github/workflows/xnu.yml`：加入 0030 防半应用、apply、源码 marker、built-tree 断言；既有 fail-closed 门禁全部保留。
- 实现提交：`e26f0b4` → `5173b8f`（修 `current_proc` 头文件）→ `292c91c`（rebase 0030 到 annibale 应用后上下文）；分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady` 已推送。

## CI、产物与静态核对

- 首次 CI 失败：run `51204604005`（head `5173b8f`），`git apply` 0030 上下文冲突；日志原样归档 `v69/ci-51204604005-failed.log`。`292c91c` 后最终 **xnu.yml run `51219514161` success**（branch `ci/v69-intel-c`，head `292c91c5614cb94e8d37e02606e36f6090fa5073`，job `158213974156`，runner `GitHub Actions 1000000456`，`2026-12-23T01:53:50Z→02:08:01Z`）；备份 run `51219463121`/`51219501099` 已取消。元数据 `v69/ci/xnu-51219514161-success.json`、`v69/ci/xnu-51219514161-jobs.json`。
- artifact `fairlady-xnu-115` id `17618460233`，235,939,273 B，created `02:07:46Z`；zip `v69/gh-xnu-51219514161/v69-artifact.zip` SHA-256 `7cd0a9d712aa252daaec0562c88a8831f59d656f1bea61ede13066cbb9ddf83c`。
- 权威产物（VM 10:28 批次）：
  - `v69/kernel-v69.macho`：138,801,368 B，SHA-256 `e510ae376ca94ca4045647aab809eb533cf197f7ee7bd89b5a4aef094d432945`。
  - `v69/kernel-v69.json`：15,342 B，SHA-256 `2e8970b058fb8006a70e1988db065c72403375a1682517795712dc88e27653ce`；`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`，CI 原样生成，未手改。
  - `v69/Mu-fairlady-payload-v69.img`：167,772,160 B，SHA-256 `3a761dc8a4197e03ac0c55ea7138ccc13a0dfbbab673c1199a5620b46d1d359a`；`payload-v69.json` SHA-256 `fcecb0984f1e76e7c61dd7c6b1ec7b93c4dfbc8b4ec789857905aed728f9098a`；`verify-v69.log` 内 `verified: true`。
  - ADT：16,644 B，SHA-256 `2222d5de393ce3bf09fe8dbec5fa63b33a08f64f1364414b2c5e0b00034730db`；trustcache：89,080 B `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`（3 modules/3708 entries）；ramdisk：1,085,568 B `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（逻辑 44 GiB，packed dbrdisk1）。
  - 固件 `v69/Mu-fairlady-v69.img`：3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v68 同字节副本，未改固件）。
  - `v69/run-v69.ps1`：11,887 B，SHA-256 `80ebc8e7e6aa733176c35d315024d672adee1d3ffa7f24f3b63dc3d09484712d`，payload 哈希守卫期望 `3a761dc8...`。
  - `v69/static-checks.log`（见 `v69/SHA256SUMS-v69.txt`）：`_priv_check_cred` 前段 `cmp w1,#0x3f0 / b.eq` 与 `cmp w1,#0x2711 / b.eq` 两路直接返回 0；`_kern_work_interval_create` 在 `0xfffffff00e3e3ce4` 为 `orr w23,w27,#0x20`、`0xfffffff00e3e3cf8 csel w27,w27,w23,ne`；`_fairlady_v69_wi_trace` 符号存在。
- 载荷组装命令（日志 `v69/payload-build-v69.log`）：
```bash
python3 tools/build-fairlady-payload.py --kernel v69/kernel-v69.macho \
  --payload-root v69/payload-root --output v69/Mu-fairlady-payload-v69.img \
  --manifest v69/payload-v69.json \
  --ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr \
  --trust-cache v33/fairlady-trustcache.bundle --size-mib 160
python3 tools/verify-v38-final-payload.py --payload v69/Mu-fairlady-payload-v69.img \
  --manifest v69/payload-v69.json --board board.toml --kernel v69/kernel-v69.macho
```

## 实机执行记录（含旧载荷偏差）

**硬约束说明**：全程 RAM-only；只执行 `adb reboot bootloader`、`fastboot boot`、`fastboot stage`、`oem ramdisk`、`oem screenshot`、`oem live-log`、`oem reboot`；无 flash/erase/UFS/GPT/unixnu/NVRAM 写，未持久化 set_active，未改 PE32，未绕过门禁；失败/偏差日志原样归档。设备结束已回 Flyme/ADB `3B164G01TZH00000`，无需用户操作。

1. **abort1（无启动）**：10:30:16 在旧工作目录尝试一次，手机既不在 ADB 也不在 fastboot，`run-v69 rc=12 elapsed=1.7s`；保存 `run-v69-abort1.out.txt`、`run-v69-abort1.rc.txt`、`fastboot_v69-abort1.log`。未触碰设备。
2. **第一次实际启动（旧载荷，偏差）**：2026-12-23 10:29:29.781 开始，Windows `C:\Users\Administrator\Doubao\chats\2026-12-23\new-chat\v69`。该目录的 `Mu-fairlady-payload-v69.img` SHA-256 为 `589c6e8be460de0fab063041684670271f1348a2254c18b6136dfde35b75d893`（旧构建），脚本 SHA-256 `4513b26cacf1589d08e911a1ca12f21df7fc56bca120a8ce0319c4c0516e682f`（守卫期望 589c）；事后核对 CDN `https://aka.doubaocdn.com/s/hQUN2IF3Lu` 仍返回 589c，**不是当前权威载荷**。采集 20 份 live-log（001、003–021，缺 002）+ 2 张 BMP（2.0s、16.9s）；10:30:49 最后 live-log #21 elapsed 28.82s；10:31:02 在 `41.40s` 观察到 Android ADB 自动回连，`rebootSent=False resetSeen=True resetAt=41.4038041 captures=22`，`RC=0`；未发送 `oem reboot`，触发源未被采样环保留。此 26 文件证据完整保存在 `v69/evidence-v69-windows.zip`（110,335 B，SHA-256 `595f01db17358810f90fc59cbda97e5bf9ae63cdf1dba6790ad8bd732c64`），VM 解压副本 `v69/evidence-v69/first-run-stale-payload/`（仅小文本与两张 JPG，BMP 在 zip 内）。**此段证据来自旧未复核载荷，仅作为调试参考，不用于 v69 验收结论。**
   - 该次日志首次捕获到 work interval 遥测：stage 669 两条 `WIC backbo62 f40000083 e0 k0`（+5.747s）与 `WIC backbo62 f200000c3 e0 k0`（+6.684s），`err=0/kret=0`；证明 v69 权限/软失败路径在 backboardd 实际生效。另见 SpringBoard pid27 抛出 `CASecureIndicatorLayerInvalidName` / `Invalid indicator name Camera`，`EX 27 6` / `XR 27 2 6`。
3. **第二次实际启动（官方当前载荷，本次验收依据）**：Windows `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v69`，10:31:09.323 开始，使用脚本 `80ebc8e7...`、载荷 `3a761dc8...`、固件 `2de26c5d...`。
   - 时间线：10:31:15.149 `adb reboot bootloader` exit=0；10:31:23.926 见 bootloader（8.8s）；10:31:24.209 `fastboot boot` exit=0；10:31:51.527 见 `fairlady-uefi`（27.3s）；10:31:56.992 `fastboot stage` exit=0；10:31:57.067 `oem ramdisk` exit=0；随后每 ~15s 截图：2.01、17.17、32.31、47.40、62.43、77.49、93.11、108.68s；10:33:57.746 在 120.68s 发送 `oem reboot`、10:33:57.789 exit=0；10:34:10.553 `REMOTE REBOOT OBSERVED at 133.45s`，ADB `3B164G01TZH00000 transport_id:2`；`rebootSent=True resetSeen=True resetAt=133.4468724 captures=102`；`run-v69.rc.txt=RC=0 elapsed=182.3s`。
   - 采集：94 份 live-log（001–094）+ 8 张 BMP（每张 9,630,774 B，1216×2640×24bpp）+ `fastboot_v69.log` 49,695 B + `run-v69.out.txt` 49,900 B + `run-v69.rc.txt` 29 B + abort1 三文件，共 108 文件；目录逐一校验 108/108 OK，清单 `v69/windows-sha256-v69.txt`，打包 `v69/evidence-v69-windows-120s.zip` 379,032 B。
   - 日志与内核状态：94/94 份 `panic=0`；没有 `FBSDisplayMode`/`V61BRK`/`preferredScale` 命中（0）。末份 `v69_live_log_094_120p0s.txt`：header `heartbeat=30167 stage=479 stage_count=1770 panic=0 fault=9465 banner=0`，`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.881s`，`stage_label=S6.30 XR 38 2 9`，`substage=1 label=S6.28 AMFI Q6 launchd_cache_loader 1`，`panic_reason=V68 W68=1 e=0 p=5 b=8806 s=8806 r=1`。**120s 窗口内核存活且可执行 `oem reboot`，v67 的 `FBSDisplayMode` 断言未复现。**
   - work interval 遥测：第二次运行采样环里**没有保留到 stage 669/WI 行**（backboardd/MobileGestalt 高频 `B.*` 事件把 48 条环刷新）；不能据此断言 WI 未调用。同一内核的第一次运行（旧载荷）已捕获两条 `e0 k0`。
   - 进程存活/退出（第二次，`SP`/`EX`/`XR` 遥测）：
     - chronod `SP 103` +6.278s → `EX 103 9` +47.814s（存活约 41.5s，明显长于 v68 的 +31.0s EX）。
     - backboardd `EX 62 6` +38.471s、`EX 245 6` +41.289s（均 `XR ns=2 code=6`）；第一次出现前未见更早的 backboardd 退出行。
     - SpringBoard 三次：`SP 212` +25.960s → `EX 212 6` +29.050s（`XR 212 2 6`，约 3.09s）；`EX 226 6` +37.707s（`XR 226 2 6`）；`EX 269 f` +45.495s。
     - 关键用户态错误文本：`+28.971s` 起始的 stderr 环捕获 `First throw call stack:`、`libc++abi: terminating due to uncaught exception of type NSException`、`ACM: LibCall_ACMContextCreate: returning, err = -5.`；`+37.698s`（SpringBoard pid226 退出前 9ms）完整捕获 `*** Terminating app due to uncaught exception 'CASecureIndicatorLayerInvalidName', reason: 'Invalid indicator name Camera' ***` 及 `First throw call stack:`。即 **SpringBoard 直接死因是未捕获的 NSException `CASecureIndicatorLayerInvalidName` / `Invalid indicator name Camera`（CoreAnimation secure indicator layer 名称校验），不是 work interval，也不是 FBSDisplayMode；该异常同时见于旧载荷第一次运行日志。**
     - +47.798–47.924s 大批用户态 daemon（appleaccountd、itunescloudd、wirelessins…、linkd、siriknowledged、biomed、healthd、passd、ReportCrash、analyticsd、configd 等）以 `rv=9` 批退；之后 `CommCenter EX 93 0` +56.239s、`configd EX 38 9` +56.796s。最终 S6.30 stage 停留在 launchd 用户态阶段，未进入真实 UI。
   - 屏幕：8 张 BMP 已转 JPG 并目视（`v69/evidence-v69/runtime/`）。2.0s 为 `FAIRLADY XNU V31 / ULTRA-EARLY SCREEN MARKER` + 早期阶段表 + 底部 `V31 LOGO MODE S6.36 S6.03 IOFINDBSD_WAIT_BOOT_MATCHING` 占位；17.2s 起至 108.0s 全部为**纯黑背景 + 静态白色 Apple logo + 底部诊断单行**（`HK=9465 VFOK=5986 VFFL=213 VFR=0x00000000 FAST=3266 REC=0 FE=9465 PAN=0`），不再有 spinner/进度条或锁屏 UI。**不是锁屏/桌面，触控未验证。**
   - 第一次运行与第二次差异：第一次旧载荷（589c）在 +41.4s 自动回 Android，第二次官方载荷（3a76）在 120s 窗口保持存活并由主机 `oem reboot` 回 Android；两次都出现同一 `CASecureIndicatorLayerInvalidName`/`Camera` 异常，且未见官方内核 panic。载荷 ADT/构建输入差异与自动复位触发源未静态定位，**不推测**，以第二次 120s 完整日志为 v69 验收依据。

## 证据归档

- 官方运行证据：`v69/evidence-v69/windows/v69/`（108 文件；逐文件 SHA-256 见 `v69/windows-sha256-v69.txt` 与 `v69/evidence-v69/runtime/v69-runtime-manifest.csv`）；压缩包 `v69/evidence-v69-windows-120s.zip`。
- 运行归档：`v69/evidence-v69/runtime/runtime_result.json`、`v69-runtime-manifest.csv`、8 张 JPG、`v69_screens_120s_contact.jpg`（8 帧拼图，94,219 B，SHA-256 `fda5434afdc769656e7adad9ef51c01acaaa4e4bae725ca158d83bee2b719f18`）、末帧 `v69_screen_085_108p0s.jpg`（SHA-256 `3d038f2cab74a9c0773bd9c8cf4a51bbb08b77c1fa3c5d47c61ec7bd75375993`）。
- Windows 最终同步：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v69\sync\` 已解包 `sync-v69-text.tar.gz`（SHA-256 `be536b466fcc52cddb3e87f6b824324ad310b5468c0b3d29a40239708441d4c2`），21/21 文件逐项 SHA-256 MATCH；原始官方运行目录 108/108 文件逐项 MATCH；回执 `v69-sync-sha256.txt`。VM 归档提交 `9037052` 已推送 fork；Windows 无 git 环境限制以 VM/CI 为准。
- 旧载荷偏差证据：`v69/evidence-v69-windows.zip`（26 文件，含两张 BMP）与 `v69/evidence-v69/first-run-stale-payload/`（小文本 + 两张 JPG，JPG SHA-256：`b7e2932064f865d43f855c3e3887d673e54cda1eceafd0e6e2f06abd450a4854`、`3af3aa3669e8724b4f206d8c049a40bd657906a6bbf652480bc1a560a3d342a9`）。`v69/windows-sha256-v69-firstrun.txt` 保留第一次 26 文件旧清单。
- 归档限制：`https://aka.doubaocdn.com/s/hQUN2IF3Lu` 仍指向旧 589c 载荷，**不可用于重跑 v69**；当前权威文件为 VM `v69/` 内已验证的 3a76 payload 与 `80eb...` 脚本，Windows 最终同步以 VM 清单为准。由于本轮实际启动两次（先旧载荷、后官方载荷），已超出预设“最多一次”；后续轮次不在旧工作目录重发脚本，且不因归档再启动设备。

## 结论与下一最小动作（v70）

- v69 结论：work interval 权限/软失败修复已合入并构建通过（run `51219514161`）；官方载荷 RAM-only 运行 120s 无 panic、自动 `oem reboot` 回 Android 成功，`FBSDisplayMode` 断言未复现；backboardd/chronod 存活时间较 v68 明显延长；但 SpringBoard 仍因未捕获 `NSException: CASecureIndicatorLayerInvalidName`（`Invalid indicator name Camera`）退出，真实锁屏/桌面未出现，触控未验证。
- v70 下一步（先静态后 CI，再最多一次 RAM-only）：
  1. 在 23G90 OS/SystemOS 反查 `CASecureIndicatorLayerInvalidName` 与 `"Camera"` indicator 注册/创建调用方，确认是 SpringBoard 自身（如 `SBStatusBar`/secure indicator 初始化）还是 BackBoard/CoreAnimation 因设备能力/显示状态（前置摄像头/传感器/刘海区域）回退创建；核对哪些设备属性/MG 键或运行时服务缺失会令它请求未注册的 `Camera` 名称。
  2. 同源解释 backboardd 两次 `rv=6` 前的 stderr 与 pid269 `rv=f` 原因；检查 +47.8s 大批 daemon `rv=9` 是否为 watchdogd/launchd 统一超时，保留完整异常文本（本轮已完整捕获 SpringBoard 异常，不再截断）。
  3. 只做最小、可审计修复或补只读遥测；不改 GPT/UFS/unixnu/NVRAM，不改 PE32，不跳门禁；静态闭环 + CI 成功后再做一次 RAM-only 实机。

## 已知约束与自动暂停

- 不重写 GPT/不重分区/不写 unixnu/NVRAM/UFS、不 flash/erase、不持久化 `set_active`；不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档。
- 未进入真实锁屏/桌面，不声称“已进桌面/触控可用”；需要物理强重启/插机/进 bootloader/拍屏或写盘/set_active 时自动暂停。当前设备已在 Flyme/ADB 在线，无需用户操作。