# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v70 停点（CI 成功 + RAM-only 实机：ExclaveOS SILManager graft，SpringBoard 首次输出原生 UI chrome，非完整锁屏/桌面）

更新时间：2026-12-23 · 实现/CI head `c0a6435`（`c0a6435d81ba51165e4862d5a473d55ec7bfd7b8`，父 `76483bf`、`dafa705`、`d60f8fd`），分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`。本轮为 RAM-only，未写 GPT/UFS/unixnu/NVRAM，未 flash/erase，未改 PE32，未绕任何门禁；设备已自动回 Flyme/ADB `3B164G01TZH00000`，无需用户操作。

## 1. 当前停点

- **一句话**：v70 在 `kern_exec.c` 建立 synthetic ExclaveOS 目录链并把两条硬编码 ExclaveOS 路径 alias 到 OS 的 `SILManager.framework`，xnu CI run `51241188007` attempt3 success（artifact `fairlady-xnu-117`）；唯一一次 RAM-only 运行 120s 无 panic、到点 `oem reboot` 自动回 Android。`FBSDisplayMode` 与 v69 的 `CASecureIndicatorLayerInvalidName` / `Invalid indicator name Camera` 在 96 份日志中均 0 命中；SpringBoard 首次实例存活约 29.4s，并在 47.7s 输出右上电池轮廓/红色低电量、底部 home indicator、右下 info 按钮等**真实原生 UI chrome**。62.1–107.7s 中心仅静态 62×62 spinner，主区逐像素完全静止；**不是完整锁屏/桌面，触控未验证**；底部 V31 诊断统计行仍叠加。
- **下一阻塞**：SpringBoard pid186 在约 +49.996s 被 SIGKILL(`rv=9`) 的触发者；backboardd `EX 181 rv=6`；pid234 重启后静态菊花/画面不刷新；ExclaveOS `S6.27 EXO_*` 直接 marker 被 48 槽 stage ring 高频事件覆盖未留存。
- **硬约束状态**：仅 `adb reboot bootloader`、`fastboot boot`、`fastboot stage`、`oem ramdisk`、`oem screenshot`、`oem live-log`、`oem reboot`。无 flash/erase/UFS/GPT/unixnu/NVRAM 写，未持久化 `set_active`，未改 `kernel.json`/`payload.json` 资格。

## 2. v70 静态方案与最小修改

- `xnu12377/patches/0031-fairlady-v70-exclaveos-graft.patch`：132 行，5,106 B，SHA-256 `8a11ffe35c3d54825ec56a5f5e3d1241f5a14f819b2f8b68fbd5c8e60fd82240`：
  1. `bsd/kern/kern_exec.c` 在 `_load_init_program` 的 Data mount 成功后、`S6.27 DATA_READY` 之后建立 synthetic ExclaveOS 目录链，把两条硬编码 ExclaveOS 路径 alias 到 `/System/Library/PrivateFrameworks/SILManager.framework`。
  2. probe `cam_mic.plist/bin` 与 `cursor.plist/bin`；置 stage marker `652/653/656/657` 与 `S6.27 EXO_SYNTH_%d` / `EXO_SYNTH_OK` / `EXO_VISIBLE` / `EXO_LOOKUP_%d`。
- 反汇编：独立 `_fairlady_v70_prepare_exclaveos` 不存在，确认内联进 `_load_init_program` `0xfffffff00e95a820`；`_fairlady_v70_exclave_entries` `0xfffffff007236100`；`0xfffffff00e95ab08..0xfffffff00e95ac90` 为 10 项 entries 循环，含 `bl 0xfffffff00e988a8c <_sysctlbyname>`（`_kernel_sysctlbyname`）、probes/vnode_lookup 与 stage alias 652/653/657。
- 门禁：`tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml` 加入 0031 防半应用、`git apply`、source marker 与 built-tree 断言，保留既有 fail-closed 门禁；未改厂商 PE32。

## 3. CI、产物与静态核对

| 项 | 结果 |
| --- | --- |
| Actions run | `xnu.yml` run `51241188007`，`run_attempt=3`，`run_number=117`，head `c0a6435d81ba51165e4862d5a473d55ec7bfd7b8`，工作流分支 `bringup/m0-build-chain`；created `03:49:26Z`、attempt3 `04:21:15Z` 开始、`04:48:46Z` 更新 success；job `158294016528`（`build`，`macos-15-intel`，runner `GitHub Actions 1000000473`，`04:25:23Z→04:48:45Z` success）。attempt1/2 hosted runner 未获配取消，备份 run `51246133740`/`51246185718` cancelled；日志 `v70/ci/actions-xnu12377-build.log` 原样归档 |
| artifact | `fairlady-xnu-117` id `17626728791`，235,942,222 B，digest `sha256:3cbde7b50cf2300048b30c4087447f6e3f1a01c5abad40221043e5230bc1a823`；本地 zip `v70/gh-xnu-51241188007/v70-artifact.zip` 一致 |
| kernel | `v70/kernel-v70.macho` 138,801,504 B SHA-256 `ed0643817832b181f4f73d0b341834c498db6d2c2333479933a48b8bd7e248ee` |
| kernel.json | `v70/kernel-v70.json` 15,342 B SHA-256 `116472513c593446a50a20f562291186a738f8315737a633e454aa9e17ab2ada`；`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`（原样未改） |
| payload | `v70/Mu-fairlady-payload-v70.img` 167,772,160 B SHA-256 `0cc437746205920c5b7d64b86ada0a47e07309ae4283e0b953a8cc1ba9e6a44a`；`v70/payload-v70.json` 2,093 B SHA-256 `f76876446ba7891a6c1e47104723da4819b3e0263be030ab05e030b46cd35cb6`；`verify-v70.log` `verified: true` |
| ADT/trustcache/ramdisk | ADT 16,644 B `3171e1126971a05b6f6697669335f031cfd528e0de02ed7c65b61b608da2f870`（root XML `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`）；trustcache 89,080 B `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`；ramdisk 1,085,568 B `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed）；kernel args 同 v69（`fbwidth=1206 fbheight=2622 fbpitch=460`） |
| firmware & script | `v70/Mu-fairlady-v70.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v69 字节一致）；`v70/run-v70.ps1` 11,887 B SHA `05c7b43b8c4c67b10d27ee78fb2265d6e26bce04e618e0213fbbcec93f5861d1`（payload 守卫 `0cc43774...`） |
| 静态/门禁 | `v70/static-checks.log` 5,126 B SHA `6eb660380481815f236c74c7fd4bd791902edac5ede51910a4e1d083caf3d01f`；`strings` 命中全部 V70 printf/EXO marker/两条 ExclaveOS 路径/SILManager target；`v70/final-checks.log` TOML/YAML/validate 11/11/test-adt 6/test-upstream 6/bash -n/git diff --check 全 OK |

## 4. 实机记录（唯一一次 RAM-only）

- **Windows 目录**：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v70`。13:08:05.020 CST 开始，脚本 `run-v70.ps1`、payload `0cc43774...`、固件 `2de26c5d...`。
- **时间线**：13:08:05.565 下发 `adb reboot bootloader`，13:08:11.084 exit0；13:08:19.923 bootloader（8.8s）；13:08:20.202 `fastboot boot` exit0；13:08:47.386 `fairlady-uefi`（27.2s）；13:08:52.893 `fastboot stage` exit0；13:08:52.953 `oem ramdisk` exit0；截图脚本时刻 2.01/16.5/31.6/47.7/62.1/77.2/93.3/107.7s；13:10:53.400（120.45s）`oem reboot` exit0；13:11:06.139（133.17s）Android ADB `3B164G01TZH00000` 回连；`rebootSent=True resetSeen=True resetAt=133.1669222 captures=104`；脚本 exit0，总耗时约 181.1s。
- **采集**：96 live-log（`v70_live_log_001_2p0s.txt`…`096_119p2s.txt`，elapsed 0.921–118.132s）+ 8 BMP（每张 9,630,774 B，1216×2640×24bpp）+ `fastboot_v70.log` 50,704 B + `run-v70-console.log` 50,371 B + `run-v70.ps1` + `windows-sha256-v70-inputs.txt` = 108 文件；`v70/windows-sha256-v70.txt` 108/108 OK；原始 zip `v70/evidence-v70-windows-120s.zip` 343,402 B SHA `636365ebd22c185e3f8552e78d038de59639dc78405749061c4b843e759c69be`。
- **日志**：96/96 `panic=0`。末份 `v70_live_log_096_119p2s.txt`：`heartbeat=26474 stage=479 stage_count=1628 panic=0 fault=8281 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.132s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；`panic_reason=V68 W68=1 e=0 p=5 b=8806 s=8806 r=1`；fault `hk=8281 vf_ok=5566 vf_fail=226 fast_ok=2489 recover_ok=0`。96 份日志中 `FBSDisplayMode`/`CASecureIndicatorLayerInvalidName`/`Invalid indicator name Camera`/`uncaught exception`/`preferredScale` 均 0 命中。
- **ExclaveOS marker 限制**：96 live-log 与 8 BMP 均未直接找到 `S6.27 EXO_*`、stage 652/653/656/657 或屏幕 `FAIRLADY XNU V70 EXCLAVEOS`。首份 elapsed 0.921s 为 `S1 START_ENTRY`；第二份 2.639s 已 `stage_count=501`、ring 从 `#458 (+2.001s)` 起，约 500 条高频 S6.27 事件覆盖瞬态 marker。**不能宣称直接观测到 patch 成功 marker，只记行为支持证据。**
- **进程**：
  - `watchdogd`：SP53 +4.166s→EX53 0 +9.806s；SP203 +28.891s→EX203 0 +50.051s；SP228 +50.156s。
  - `SpringBoard`：SP186 +20.577s（+23.1–25.98s stderr 仅 objc duplicate-class 警告：`ReplayKit`/`AudioConferenceControlCenterModule.bundle`、`MobileStoreDemoKit`/`StoreDemoPlugin.servicebundle`，无 NSException/Camera 文本）→EX186 **rv=9** +49.996s（SIGKILL，约存活 29.42s）；SP234 +51.944s，至 118.132s 未见 EX234（约 66s；stderr 仅截断时间戳/前缀片段）。
  - `backboardd`：SP62 +4.179s→EX181 rv=6 +48.930s；+49.93–50.00s、+51.4–54.46s 仍有 B.* I/O 查询遥测，新 SP 事件未留存。
  - `chronod`：SP107 +7.255s→EX107 rv=9 +59.396s（约 52.1s；v69 +47.814s）。
  - `CommCenter EX 93 9` +70.306s、`configd EX 38 9` +70.310s；+56.35/+56.71/+59.32s 三波 daemon rv=9/f；SpringBoard 186 SIGKILL 早于 watchdogd 203 exit0 约 55ms，因果未证明。
- **屏幕（BMP→JPG 见 `v70/evidence-v70/runtime/`）**：
  - 2.0s：`FAIRLADY XNU V31 / ULTRA-EARLY SCREEN MARKER` 占位（nonblack 976,203）。
  - 16.5s：黑底静态白色 Apple logo，无进度条（nonblack 50,822）。
  - 31.6s：Apple logo 消失，仅底部诊断 stats 行（6,096 px，bbox y=2514..2534）。
  - 47.7s：**SpringBoard 真实原生 UI chrome 出现**——右上电池轮廓+红色填充（54 个低电量红像素）、底部居中 home indicator、右下圆形 `i` info 图标；无 Apple logo/锁屏文字/壁纸；nonblack 14,763，bbox (0,78,1216,2616)；底栏仅 `HK=5313 VFOK=3810 VFFL=7 VFR=0X00000000 FAST=1496 REC=0 FE=5313 PAN=0`。
  - 62.1/77.2/93.3/107.7s：中心静态 62×62 px spinner（bbox 577,1289–639,1351，nonblack 1,182）+ 底部 stats 行；四帧主区 y<2500 **numpy 逐像素完全相等（max diff 0）**；相邻帧 changed>8 仅 348/344/288 px（全在底部 y=2520..2534）。**不是完整锁屏/桌面，触控未验证**；底部 V31 诊断统计行仍残留覆盖。

## 5. 归档与同步

- VM 归档：`docs/2026-12-23-v70-exclaveos-silmanager.zh.md`、`porting.toml`（device.summary + firmware findings/completion/limits/next_action/evidence）、`HANDOFF.md`、`v70/evidence-v70/runtime/runtime_result.json`、`v70-runtime-manifest.csv`、8 JPG、`v70_screens_contact.jpg`（92,066 B SHA `ad0ce287b6ce7062c2c19ecadfccd2db0fe6c20169d3181de7cd86e525eeed0c`）、末帧 `v70_screen_087_107p7s.jpg`（63,370 B SHA `22fad374782dc5585770d7663c08b3cb66ee36b517a345d1dc6f2234e07fc7ae`）、`v70/manifest-v70.json`、`v70/SHA256SUMS-v70.txt`、`v70/static-checks.log`、`v70/final-checks.log`。
- Git：VM 为唯一真源；大文件（img/macho/zip/bmp/jpg/evidence）不入 Git；Windows 无 git 为已知环境限制。
- 首版归档 commit `a42e986` 已 push fork；`v70/sync-v70-text.tar.gz` 551,968 B SHA `74128cf1...cf831a`（CDN `https://aka.doubaocdn.com/s/nlIPj97PCI`）解包到 Windows `...\new-chat-2\v70\sync\`：21/21 项文本 SHA MATCH、原始运行目录 108/108 项证据 MATCH（回执 `SYNC_SUMMARY ok=21 bad=0`、`RUN_108_SUMMARY ok=108 bad=0`）；追加本记录后重生成 manifest/SHA 并做最终同步。

## 6. 下一步 v71

1. 静态反查 SpringBoard pid186 约 +49.996s 被 SIGKILL(`rv=9`) 的触发者（launchd job watchdog 超时/Jetsam/TCC/初始化阻塞）、backboardd EX181 `rv=6`、+56.3/+56.7/+59.3s daemon 批量 `rv=9/f` 是否同源；在 v71 只读遥测记录完整 exit/signal/调用归因。
2. 关键 `S6.27 EXO_*` marker 增加持久化/独立快照，不再只写 last-48 ring；直接记录 `preferredScale`/display mode 返回值。
3. 定位 pid234 重启后静态菊花、backboardd 重启后画面不刷新的首个缺失服务/XPC/权限/sandbox/entitlement 或 CoreAnimation/GPU/显示合成问题；让真实锁屏/桌面动态刷新，再隐藏/停止 V31 早期诊断占位行。
4. 保持 RAM-only 与全部硬约束；先静态+CI success，再最多一次实机；触控按阶段 D 另做。

## 7. 硬约束

- 不重写/修改 GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档。
- 每轮先静态核对+CI 成功，再做最多一次 RAM-only 实机；未实机前不写“已进桌面/触控可用”；已在 Flyme/ADB 时不要重复启动。
- 自动暂停：需要用户物理强重启、插机、进 bootloader、拍屏；需要改 GPT/写 UFS/重写 unixnu/持久化 `set_active`；需要改 PE32/绕门禁/伪造资格；已进入真实锁屏/桌面需目视确认。

## 8. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-23-v70-exclaveos-silmanager.zh.md`；配置记录：`porting.toml`、`HANDOFF.md`。
- 构建：`v70/kernel-v70.macho`、`v70/kernel-v70.json`、`v70/Mu-fairlady-payload-v70.img`、`v70/payload-v70.json`、`v70/Mu-fairlady-v70.img`、`v70/run-v70.ps1`、`v70/gh-xnu-51241188007/v70-artifact.zip`、`v70/ci/*`、`v70/verify-v70.log`、`v70/payload-build-v70.log`、`v70/static-checks.log`。
- 证据：`v70/evidence-v70/windows/`（108 文件）、`v70/evidence-v70-windows-120s.zip`、`v70/evidence-v70/runtime/`（runtime_result.json、v70-runtime-manifest.csv、8 JPG、contact sheet）。
- 归档清单：`v70/manifest-v70.json`、`v70/SHA256SUMS-v70.txt`、`v70/final-checks.log`、`v70/sync-v70-text.tar.gz`。
- Windows 原始运行目录：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v70`。
