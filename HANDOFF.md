# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v69 停点（CI 成功 + RAM-only 实机：WI 生效，SpringBoard 仍因 Camera secure indicator NSException 退出）

更新时间：2026-12-23 · 实现/CI head `292c91c`（父 `f4519d7`、`5173b8f`；`e26f0b4` 为原始实现），分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`。本轮为 RAM-only，未写 GPT/UFS/unixnu/NVRAM，未 flash/erase，未改 PE32，未绕任何门禁；设备已自动回 Flyme/ADB `3B164G01TZH00000`，无需用户操作。

## 1. 当前停点

- **一句话**：v69 修复 `PRIV_WORK_INTERVAL` 拒绝与 CA_CLIENT work interval 硬失败，xnu CI run `51219514161` success（artifact `fairlady-xnu-115`）；官方载荷 RAM-only 运行 120s 无 panic、到点 `oem reboot` 自动回 Android。`FBSDisplayMode` 断言仍未复现，但 SpringBoard 仍被未捕获 NSException 击穿：`+37.698s` stderr 完整捕获 `*** Terminating app due to uncaught exception 'CASecureIndicatorLayerInvalidName', reason: 'Invalid indicator name Camera' ***`（pid226，`EX 226 6` +37.707s）。屏幕 17.2–108.0s 为黑底静态白色 Apple logo + 底部诊断单行，**不是锁屏/桌面，触控未验证**。
- **下一阻塞**：SpringBoard `CASecureIndicatorLayerInvalidName` / `Invalid indicator name Camera` 的调用方与最小修复；另需解释 backboardd 两次 `rv=6`、SpringBoard pid269 `rv=f`、+47.8s 大批 daemon `rv=9`。
- **硬约束状态**：仅 `adb reboot bootloader`、`fastboot boot`、`fastboot stage`、`oem ramdisk`、`oem screenshot`、`oem live-log`、`oem reboot`。无 flash/erase/UFS/GPT/unixnu/NVRAM 写，未持久化 `set_active`，未改 `kernel.json`/`payload.json` 资格。

## 2. v69 静态定位与最小修改

- `xnu12377/patches/0030-fairlady-v69-work-interval.patch`：135 行，4,676 B，SHA-256 `659f4ce9c44ac0b325c0a992e43b45879028922c96747f3a95c1ca4440ef5cd3`（rebase 到 annibale 92 补丁应用后上下文）：
  1. `bsd/kern/kern_priv.c::priv_check_cred()`：MAC 检查前仅对 `PRIV_WORK_INTERVAL` 直接 `return 0`，其他权限不变。
  2. `osfmk/kern/work_interval.c::kern_work_interval_create()`：非 app CA_CLIENT 不再 `KERN_NOT_SUPPORTED`；非 app 分支和第二次 `task_set_ca_client_wi()` 失败均置 `WORK_INTERVAL_FLAG_IGNORED`（0x20）后继续创建/返回成功。
  3. `bsd/kern/sys_work_interval.c`：只读遥测 `fairlady_early_log_event(669U, ...)`，只记录 SpringBoard/backboardd/chronod 或任意错误，标签 `WI<phase> <name6><pid> f<flags> e<err> k<kret>`；`f` 为调用方输入 `wicp_create_flags`，不是 OR 后 ignored 位。
- 门禁：`tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml` 加入 0030 防半应用、`git apply`、`WORK_INTERVAL_FLAG_IGNORED` marker 与 built-tree 断言，保留全部既有 fail-closed 检查。
- 提交历史：`e26f0b4`（实现）→ `5173b8f`（补 `current_proc` 头）→ `292c91c`（rebase 0030；最终 CI head）。

## 3. CI、产物与静态核对

| 项 | 结果 |
| --- | --- |
| 首跑失败 `51204604005` | head `5173b8f`，`git apply` 0030 因上下文失败；日志 `v69/ci-51204604005-failed.log` 原样归档 |
| 最终成功 `51219514161` | `xnu.yml`，branch `ci/v69-intel-c`，head `292c91c5614cb94e8d37e02606e36f6090fa5073`，job `158213974156`，runner `GitHub Actions 1000000456`，`2026-12-23T01:53:50Z→02:08:01Z` success；元数据 `v69/ci/xnu-51219514161-success.json`、`xnu-51219514161-jobs.json` |
| artifact | `fairlady-xnu-115` id `17618460233`，235,939,273 B，created `02:07:46Z`；zip `v69/gh-xnu-51219514161/v69-artifact.zip` SHA-256 `7cd0a9d712aa252daaec0562c88a8831f59d656f1bea61ede13066cbb9ddf83c` |
| kernel | `v69/kernel-v69.macho` 138,801,368 B SHA-256 `e510ae376ca94ca4045647aab809eb533cf197f7ee7bd89b5a4aef094d432945` |
| kernel.json | `v69/kernel-v69.json` 15,342 B SHA-256 `2e8970b058fb8006a70e1988db065c72403375a1682517795712dc88e27653ce`；`loadable=true`, `instruction_relocation_complete=true`, `runtime_qualified=true`, `device_runtime_tested=false`（原样未改） |
| payload | `v69/Mu-fairlady-payload-v69.img` 167,772,160 B SHA-256 `3a761dc8a4197e03ac0c55ea7138ccc13a0dfbbab673c1199a5620b46d1d359a`；`payload-v69.json` 2,093 B SHA-256 `fcecb0984f1e76e7c61dd7c6b1ec7b93c4dfbc8b4ec789857905aed728f9098a`；`verify-v69.log` `verified: true` |
| ADT/trustcache/ramdisk | ADT 16,644 B `2222d5de393ce3bf09fe8dbec5fa63b33a08f64f1364414b2c5e0b00034730db`；trustcache 89,080 B `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`（3 modules/3708 entries）；ramdisk 1,085,568 B `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed） |
| firmware & script | `v69/Mu-fairlady-v69.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（复用 v68）；`v69/run-v69.ps1` 11,887 B SHA `80ebc8e7e6aa733176c35d315024d672adee1d3ffa7f24f3b63dc3d09484712d`（payload 守卫 `3a761dc8...`） |
| 静态核对 | `v69/static-checks.log`：`_priv_check_cred` `cmp w1,#0x3f0` / `cmp w1,#0x2711` 两路返回 0；`_kern_work_interval_create` `0xfffffff00e3e3ce4 orr w23,w27,#0x20`、`0xfffffff00e3e3cf8 csel w27,w27,w23,ne`；`_fairlady_v69_wi_trace` 存在；`payload-build-v69.log` 5,990 B |

## 4. 实机记录（实际启动两次的偏差必须保留）

1. **abort1**：10:30:16 尝试，手机不在 ADB/fastboot，`rc=12 elapsed=1.7s`，未启动；`run-v69-abort1.*`、`fastboot_v69-abort1.log` 归档。
2. **第一次实际启动（旧载荷，偏差，不作为验收）**：10:29:29.781 开始，Windows `C:\Users\Administrator\Doubao\chats\2026-12-23\new-chat\v69`；旧载荷 SHA `589c6e8be460de0fab063041684670271f1348a2254c18b6136dfde35b75d893`、旧脚本 SHA `4513b26cacf1589d08e911a1ca12f21df7fc56bca120a8ce0319c4c0516e682f`（守卫旧 hash）。20 live-log（001、003–021）+ 2 BMP；`41.40s` 自动 Android ADB 回连，`rebootSent=False resetSeen=True captures=22`，`RC=0`。证据 zip `v69/evidence-v69-windows.zip` 110,335 B SHA `595f01db17358810f0ced90fc59cbda97e5bf9ae63cdf1dba6790ad8bd732c64`，解压小文本/2 JPG 在 `v69/evidence-v69/first-run-stale-payload/`。该次捕获 stage 669 `WIC backbo62 f40000083 e0 k0`、`WIC backbo62 f200000c3 e0 k0`（`e0 k0`），并见 `CASecureIndicatorLayerInvalidName`/`Camera` 与 pid27 `EX 27 6`。
   - **根因（已核对）**：`https://aka.doubaocdn.com/s/hQUN2IF3Lu` 当前仍返回旧 589c（10:40 VM 实测）；该链接不能用于重跑 v69。
3. **第二次实际启动（官方当前载荷，验收依据）**：Windows `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v69`，10:31:09.323 开始，脚本 `80eb...`、payload `3a76...`、固件 `2de26...`。
   - 时间线：10:31:15.149 `adb reboot bootloader` exit0；10:31:23.926 bootloader（8.8s）；10:31:24.209 `fastboot boot` exit0；10:31:51.527 `fairlady-uefi`（27.3s）；10:31:56.992 `fastboot stage` exit0；10:31:57.067 `oem ramdisk` exit0；截图 2.01/17.17/32.31/47.40/62.43/77.49/93.11/108.68s；10:33:57.746 在 120.68s 发 `oem reboot` exit0；10:34:10.553 在 133.45s 观察 Android ADB `3B164G01TZH00000 transport_id:2`；`rebootSent=True resetSeen=True resetAt=133.4468724 captures=102`；`RC=0 elapsed=182.3s`。
   - 采集：94 live-log（001–094）+ 8 BMP（9,630,774 B each）+ `fastboot_v69.log` 49,695 B + `run-v69.out.txt` 49,900 B + `run-v69.rc.txt` 29 B + abort1 3 文件 = 108 文件；`v69/windows-sha256-v69.txt` 108/108 OK；`v69/evidence-v69-windows-120s.zip` 379,032 B。
   - 94/94 `panic=0`；检索 `FBSDisplayMode`/`V61BRK`/`preferredScale` 0 命中。末份 `v69_live_log_094_120p0s.txt`：`heartbeat=30167 stage=479 stage_count=1770 panic=0 fault=9465 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.881s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 label=S6.28 AMFI Q6 launchd_cache_loader 1`；`panic_reason=V68 W68=1 e=0 p=5 b=8806 s=8806 r=1`。
   - 进程：chronod `SP 103` +6.278s → `EX 103 9` +47.814s；backboardd `EX 62 6` +38.471s、`EX 245 6` +41.289s；SpringBoard `SP 212` +25.960s → `EX 212 6` +29.050s，`EX 226 6` +37.707s，`EX 269 f` +45.495s；+28.971s 见 `libc++abi ... uncaught exception of type NSException` 与 `ACM: LibCall_ACMContextCreate: returning, err = -5.`；+37.698s 完整见 `CASecureIndicatorLayerInvalidName` / `Invalid indicator name Camera`；+47.798–47.924s 大量 daemon `rv=9`，+56.239s `CommCenter EX 93 0`，+56.796s `configd EX 38 9`。
   - work interval：官方运行采样环没有保留 stage669/WI 行（backboardd/MG 高频 `B.*` 刷新），仅第一次旧载荷日志有两条 `e0 k0`；同一内核，不能据此断言官方运行未调用。
   - 屏幕：BMP→JPG 目视（`v69/evidence-v69/runtime/`）：2.0s `FAIRLADY XNU V31 / ULTRA-EARLY SCREEN MARKER` + `V31 LOGO MODE S6.36 S6.03 IOFINDBSD_WAIT_BOOT_MATCHING`；17.2–108.0s 纯黑背景 + 静态白色 Apple logo + 底部诊断单行（`HK=9465 VFOK=5986 VFFL=213 VFR=0x00000000 FAST=3266 REC=0 FE=9465 PAN=0`）；非锁屏/桌面、触控未验证。
   - 两次差异（旧 589c +41.4s 自发回 Android vs 官方 3a76 120s 存活并由主机复位）尚未静态定位，不推测；以第二次 120s 完整日志为验收依据。

## 5. 归档与同步

- VM 归档：`docs/2026-12-23-v69-work-interval-unblock.zh.md`、`porting.toml`（firmware findings/completion/limits/next_action/evidence + device.summary）、`HANDOFF.md`、`v69/evidence-v69/runtime/runtime_result.json`、`v69-runtime-manifest.csv`、`v69_screens_120s_contact.jpg`、8 JPG、`v69/manifest-v69.json`、`v69/SHA256SUMS-v69.txt`、`v69/static-checks.log`、`v69/final-checks.log`。
- Git：VM 为唯一真源；大文件（img/macho/zip/bmp/jpg/evidence）不入 Git；Windows 无 git 为已知环境限制。
- Windows 最终同步：已完成。`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v69\sync\` 接收 `sync-v69-text.tar.gz`（SHA-256 `be536b466fcc52cddb3e87f6b824324ad310b5468c0b3d29a40239708441d4c2`），同步集 21/21 文件逐项 SHA-256 MATCH；官方原始运行目录 108/108 文件逐项 MATCH；Windows 回执 `v69-sync-sha256.txt` 记 `SYNC_SUMMARY ok=21 bad=0`，控制台记 `RUN_108_SUMMARY ok=108 bad=0`。VM commit `9037052` 已 push fork；Windows 无 git 为已知环境限制，以 VM/CI 为准。

## 6. 下一步 v70

1. 静态反查 `CASecureIndicatorLayerInvalidName` 与 `"Camera"` secure indicator 的创建/注册调用方（SpringBoard/CoreAnimation/BackBoard），确认为何请求未注册的 Camera indicator（设备能力/MG 键/显示或前置摄像头状态缺失）；查 `pid269 f`、backboardd `rv=6` 前的 stderr，以及 +47.8s daemon `rv=9` 波是否 watchdogd/launchd 统一超时。
2. 只做最小可审计修复或只读遥测，保留完整错误文本（不截断）；不改 GPT/UFS/unixnu/NVRAM、不改 PE32、不跳门禁；先静态+CI 成功，再最多一次 RAM-only；目标 SpringBoard/backboardd 持续存活、真实锁屏/桌面出现，触控阶段 D 另做。
3. 归档轮次模板：docs/porting/runtime_result.json/manifest/SHA256SUMS/final-checks.log/HANDOFF，VM commit/push fork，Windows sync 逐项 SHA-256 MATCH；大文件 tar+SHA 同步、不入 Git。

## 7. 硬约束

- 不重写/修改 GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档。
- 每轮先静态核对+CI 成功，再做最多一次 RAM-only 实机；未实机前不写“已进桌面/触控可用”；已在 Flyme/ADB 时不要重复启动。
- 自动暂停：需要用户物理强重启、插机、进 bootloader、拍屏；需要改 GPT/写 UFS/重写 unixnu/持久化 `set_active`；需要改 PE32/绕门禁/伪造资格；已进入真实锁屏/桌面需目视确认。

## 8. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-23-v69-work-interval-unblock.zh.md`；配置记录：`porting.toml`、`HANDOFF.md`。
- 构建：`v69/kernel-v69.macho`、`v69/kernel-v69.json`、`v69/Mu-fairlady-payload-v69.img`、`v69/payload-v69.json`、`v69/Mu-fairlady-v69.img`、`v69/run-v69.ps1`、`v69/gh-xnu-51219514161/v69-artifact.zip`、`v69/ci/*`、`v69/verify-v69.log`、`v69/payload-build-v69.log`、`v69/static-checks.log`。
- 官方证据：`v69/evidence-v69/windows/v69/`（108 文件）、`v69/evidence-v69-windows-120s.zip`、`v69/evidence-v69/runtime/`（runtime_result.json、v69-runtime-manifest.csv、8 JPG、contact sheet）。
- 旧载荷证据：`v69/evidence-v69-windows.zip`（26 文件）、`v69/evidence-v69/first-run-stale-payload/`、`v69/windows-sha256-v69-firstrun.txt`。
- 归档清单：`v69/manifest-v69.json`、`v69/SHA256SUMS-v69.txt`、`v69/final-checks.log`、`v69/sync-v69-text.tar.gz`。
- Windows 原始运行目录：官方 `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v69`；第一次旧载荷 `C:\Users\Administrator\Doubao\chats\2026-12-23\new-chat\v69`。