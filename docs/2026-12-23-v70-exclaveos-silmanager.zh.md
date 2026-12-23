# v70：为 SILManager 合成 ExclaveOS 路径并 alias 到 OS 卷 SILManager.framework 资源（2026-12-23）

## 1. 当前阶段与假设

- **阶段 A（显示模式/scale 已消除断言；SpringBoard 真实渲染接管前的用户态崩溃）**。v69 已确认 `FBSDisplayMode (1206x2622/0)` 断言未复现，首个明确用户态根因是 SpringBoard 未捕获 `NSException: CASecureIndicatorLayerInvalidName` / `Invalid indicator name Camera`（pid226，`+37.707s EX 226 6`）。v70 目标：让 QuartzCore 的 `CASecureIndicatorLayer` 能通过 `SILManager` 查到 `Camera` 的 indicator type，消除该异常，观察 SpringBoard/BackBoard 是否开始真实渲染并继续暴露下一个缺失项。
- **假设**：`SILManager` 只按两个硬编码 ExclaveOS 绝对路径查找 manifest 资源；本 bring-up root 没有独立 ExclaveOS 卷。真实 iOS 26.6.2 OS 卷 `SILManager.framework` 内保留了语义相同的 `cam_mic.plist/bin`、`cursor.plist/bin`（`blobmd5` 相同、`Camera type=0`、两个 `.bin` SHA-256 与 ExclaveOS 完全一致），因此只需在运行期用 `kern.apfs_synthetic` 建 ExclaveOS 空目录链并 alias 到 OS framework，无需改 Data seed、NVRAM 或任何持久化状态。
- **硬约束**：RAM-only；不写 GPT/UFS/unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商 PE32、不手改 `kernel.json`/`payload.json` 资格、不绕过 fail-closed 门禁。

## 2. v70 静态定位

### 2.1 v69 崩溃调用链（已闭环）

- QuartzCore `-[CASecureIndicatorLayer _copyRenderLayer:layerFlags:commitFlags:]`（VA `0x183ff2eb8`）→ `privacyIndicatorType`（stub `0x1842beac0`）→ `__ZL22indicator_id_from_nameP8NSString`（VA `0x1840d92e8`）；`id == -1` 时在 `0x183ff2fe0`–`0x183ff3008` 调 `_objc_msgSend$raise:format:`，以 `CASecureIndicatorLayerInvalidName`（`0x1ee999520`）和 `Invalid indicator name %@`（`0x1ee999540`）抛异常。`Camera` 是 layer 的 `privacyIndicatorType`，不是 MG key。
- `indicator_id_from_name()` 读取 weak 指针槽 `0x1ee62cf88` 当前值 `0x26d4095d0`（非零），走 SILManager 快路径：`SILManagerIndicatorTypeIDFromName`（实际函数 `0x26d4095d0`，stub `0x186bea9d0`）。只有全局为 0 才走内建 `isEqualToString:` 回退 `Camera`/`Microphone`/`MicrophoneAccessibility`/`FaceID`。
- SILManager（镜像 `/tmp/dsc/SILManager`，反汇编 `/tmp/sil_dis.txt`）：`_SILManagerIndicatorTypeIDFromName` VA `0x26d4095d0` → `[NSString stringWithCString:name encoding:4]` → `[SILManifest manifest]` → `[manifest indicatorFromName:error:NULL]`；nil 返回 `-1`，否则 `[indicator type]`。`SILManifest +manifest` getter VA `0x26d42b088`（once_token `0x2802e1530`，初始化闭包 `0x26d42aacc`，结果静态变量 `0x2802e3ff8`）。
- `resolvedManifestDirectory`（`0x26d43cd9c`）只枚举两个硬编码、以 `/` 结尾的绝对路径：
  1. `/private/preboot/Cryptexes/ExclaveOS/System/ExclaveKit/System/Library/PrivateFrameworks/SILManagerAssets.framework/`
  2. `/private/preboot/Cryptexes/ExclaveOS/System/ExclaveKit/System/Library/Frameworks/SILManagerComponent.framework/secureindicatorassets/`
- v48 patch 0015 只合成 `/private/preboot/Cryptexes`、`/private/preboot/Cryptexes/OS`、`/private/preboot/Cryptexes/App`，并 graft `/dev/disk4s2`→OS、`/dev/disk4s3`→App；运行根没有 `ExclaveOS`，故 `SILManifest.manifest` 查不到 `Camera`，返回 nil → `-1` → 抛异常。

### 2.2 ExclaveOS 真实资产与 OS framework 资源等价性（已核对）

- 从 iPhone18,3 26.6.2 23G90 IPSW 提取的 `Ap,ExclaveOS` 卷（`094-95494-093.dmg.aea`，AEA 解密后 APFS sealed；因普通解析器不支持 hashed/fext 节点，自写 `/tmp/exclave_extract.py` 解析 fext tree + decmpfs）得到 15 个资产（`/tmp/v70-assets/`、tar `/tmp/fairlady-exclave-assets-v70.tar.gz` 5,680,641 B SHA-256 `d1d21424c4ed800b582fa1db70ec84c2864176ae4149e9b436ec5fa03ce47f9a`，CDN `https://aka.doubaocdn.com/s/hFoozis5Ic`）：
  - `SILManagerAssets.framework/cam_mic.plist` root `indicators=4`、`blobmd5=8a5a131870b7ba78a17a4385c6692d83`；`Shadow` type255、`MicrophoneAccessibility` type2、`Microphone` type1、`Camera` type0（extent 39/frames 1220，第一帧 size 0.0/dataOffset 0/dataSize 150）。
  - `secureindicatorassets/cursor.plist` root `cursors=120`、`cursor.bin` 16,416,000 B；其余约束 plist 为机型/配置子类文件。
- 真实 OS 卷 `/home/user/build/aea-v33/os/094-96558-090.dmg`（9,758,048,256 B SHA-256 `6fd8b6cfea6cdca8b3ef6e6e5847cd12f7a301207cd8c31b1877600d3dfcb2e7`，`LuckG23G90.V57OS` UUID `8b502f54-95fa-40d0-b5cc-2cefa737dfd0`，unsealed APFS，用 `/tmp/apfs_nock.py` 正常解析）根下 `/System/Library/PrivateFrameworks/SILManager.framework` 已含：
  - `cam_mic.plist` 276,586 B SHA-256 `84195e75043fef773a732616f33744cf2ad14eddfafb282836315c4a0157268e`（binary plist；root `indicators=4`, `blobmd5` 与 ExclaveOS 相同；`Camera type=0` 同 extent/frames/Bpr）。
  - `cam_mic.bin` 2,713,776 B SHA-256 `f17349890dff3cc5ba6bfbead9ebfc7a7f99ef1d37bc8738097dbf46e059f882`（与 ExclaveOS `cam_mic.bin` 相同）。
  - `cursor.plist` 16,435 B SHA-256 `b10c8d08498123eb4b2926df6cc4feab98beed960f6820dcaabfa29381935847`（root `cursors=120`，120 条同名同字段；比 ExclaveOS 的 121 KB XML 小，仅编码/字段形式差异）。
  - `cursor.bin` 16,416,000 B SHA-256 `8c5b461ecb07e0eb1f61fa18c56c07b9058bbe0452a2c7a388fdb4d887212352`（与 ExclaveOS `cursor.bin` 相同）。
  - 另有 `cam_mic_constraints.plist` 620 B、`Info.plist` 935 B、`_CodeSignature`；无 `cam_mic_J700~mac*` 等机型子类文件。
- OS 卷 `/private/preboot` 存在，`/private/preboot/Cryptexes` 不存在；root APFS mount 与 synthetic 父目录同卷，故可直接 `kern.apfs_synthetic` 建链 + alias（同一 target directory 同时用于两个硬编码目录）。OS 卷无 `/System/ExclaveKit` 与 `/private/preboot/Cryptexes/ExclaveOS`。

## 3. 最小修改与门禁

- 补丁：`xnu12377/patches/0031-fairlady-v70-exclaveos-graft.patch`，132 行，SHA-256 `8a11ffe35c3d54825ec56a5f5e3d1241f5a14f819b2f8b68fbd5c8e60fd82240`（commit `c0a6435`；前序 `dafa705`/`76483bf` 为旧 Data-seed/graft 方案，已弃用）。
- 仅改 `bsd/kern/kern_exec.c`：
  - `fairlady_v70_exclave_entries[]` 10 项按序通过 `kernel_sysctlbyname("kern.apfs_synthetic", ...)` 创建：`/private/preboot/Cryptexes/ExclaveOS` → `.../System` → `.../System/ExclaveKit` → `.../System/ExclaveKit/System` → `.../System/Library` → `.../PrivateFrameworks`；`.../PrivateFrameworks/SILManagerAssets.framework=/System/Library/PrivateFrameworks/SILManager.framework`；`.../Library/Frameworks`；`.../Frameworks/SILManagerComponent.framework`（空目录）；`.../SILManagerComponent.framework/secureindicatorassets=/System/Library/PrivateFrameworks/SILManager.framework`。
  - 先 `vnode_lookup` 验证 target 存在；逐项建 synthetic；对 4 条 probe（两目录下 `cam_mic.plist/bin`、`cursor.plist/bin`）逐个 `vnode_lookup` 确认可见。
  - marker：`S6.27 EXO_SYNTH_OK`（652）、`S6.27 EXO_VISIBLE`（656）、失败 `S6.27 EXO_SYNTH_<err>`/`EXO_LOOKUP_<err>`（653/657），以及 `FAIRLADY XNU V70 EXCLAVEOS: ...`。
  - 在 `fairlady_v54_prepare_owner_data()` Data mount 成功/`S6.27 DATA_READY` 后、`fairlady_live_set_substage_code` 前调用；alias 失败不改变 Data mount `error`，但打印 `FAIRLADY XNU V70 EXCLAVEOS: alias error=<n>`。
- 门禁：`tools/build-fairlady-xnu12377.sh` 在 v69 校验后新增 0031 幂等 apply、source marker 断言与 `bash -n`；`.github/workflows/xnu.yml` 新增 0031 文件/source/built binary/built_exec 多组 fail-closed 断言（含两个硬编码路径、target、`fairlady_v70_exclave_entries`、`kern.apfs_synthetic`、`SILManagerAssets.framework/cam_mic.plist`、`secureindicatorassets/cursor.plist`）；PyYAML 解析通过。
- 仓库 commit：`dafa705`（原始 ExclaveOS graft/Data-seed 版）→ `76483bf`（data-seed workflow 改 `macos-15-intel`）→ **`c0a6435`（当前 HEAD，OS framework alias 版，push fork `bringup/m0-build-chain`）**。旧 `.github/workflows/data-seed-exclave.yml` 与 `scripts/augment-fairlady-data-seed.py` 保留在历史中但未使用，两次 dispatch run `51238866943`、`51238986060` 均取消。

## 4. CI、产物与静态核对

| 项 | 结果 |
| --- | --- |
| Actions run | `xnu.yml` run `51241188007`，`run_attempt=3`，`run_number=117`，工作流分支 `bringup/m0-build-chain`，head `c0a6435d81ba51165e4862d5a473d55ec7bfd7b8`；`2026-12-23T03:49:26Z` 创建，attempt3 于 `04:21:15Z` 开始、`04:48:46Z` 更新为 success；job `158294016528`（`build`，`macos-15-intel`，runner `GitHub Actions 1000000473`，`04:25:23Z→04:48:45Z` success）。attempt1/2 因 hosted macOS runner 未获配（runner-not-acquired）取消，备份 run `51246133740`/`51246185718` 已 cancelled；日志 `v70/ci/actions-xnu12377-build.log` 原样归档 |
| artifact | `fairlady-xnu-117` id `17626728791`，235,942,222 B，digest `sha256:3cbde7b50cf2300048b30c4087447f6e3f1a01c5abad40221043e5230bc1a823`；本地 `v70/gh-xnu-51241188007/v70-artifact.zip` 与 digest 一致 |
| kernel | `v70/kernel-v70.macho` 138,801,504 B，SHA-256 `ed0643817832b181f4f73d0b341834c498db6d2c2333479933a48b8bd7e248ee` |
| kernel.json | `v70/kernel-v70.json` 15,342 B，SHA-256 `116472513c593446a50a20f562291186a738f8315737a633e454aa9e17ab2ada`；`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`（CI 原样生成，未手改） |
| 静态核对 | `v70/static-checks.log` 5,126 B，SHA-256 `6eb660380481815f236c74c7fd4bd791902edac5ede51910a4e1d083caf3d01f`：`strings` 命中全部 V70 printf、`S6.27 EXO_SYNTH_%d` / `EXO_SYNTH_OK` / `EXO_VISIBLE` / `EXO_LOOKUP_%d`、两条 ExclaveOS 硬编码路径及 `/System/Library/PrivateFrameworks/SILManager.framework`；`llvm-nm` 见 `_fairlady_v70_exclave_entries` `0xfffffff007236100`；`_load_init_program` `0xfffffff00e95a820` 内联 `0xfffffff00e95ab08..0xfffffff00e95ac90` 为 10 项 entries 循环，含 `bl 0xfffffff00e988a8c <_sysctlbyname>`（即 `_kernel_sysctlbyname`）与 probes/`vnode_lookup`/stage alias 652/653/657。独立符号 `_fairlady_v70_prepare_exclaveos` 不存在，确认被编译器内联 |
| 静态门禁 | TOML/YAML 解析 OK、`validate_fairlady_config.py` RC=0（11/11 resources 校验）、`test-adt.py` 6 tests OK、`test-upstream.py` 6 tests OK、`bash -n tools/build-fairlady-xnu12377.sh` RC=0、`git diff --check` RC=0；见 `v70/final-checks.log` |

## 5. payload 与门禁验证

- 输入：`v70/kernel-v70.macho` + `v70/kernel-v70.json`、v70 生成 ADT、`v33/fairlady-trustcache.bundle`、`v37/data-seed/owner-data-44gib.dbr`、`v70/payload-root/unixnu.toml`。保留 v69 的 `fbwidth=1206 fbheight=2622 fbpitch=460` 与 `native-ufs-root=1 native-ufs-diagnostics=1`，未改任何资格字段。
- `v70/Mu-fairlady-payload-v70.img`：167,772,160 B（160 MiB），SHA-256 `0cc437746205920c5b7d64b86ada0a47e07309ae4283e0b953a8cc1ba9e6a44a`，content 140,114,067 B；`v70/payload-v70.json` 2,093 B SHA-256 `f76876446ba7891a6c1e47104723da4819b3e0263be030ab05e030b46cd35cb6`；`v70/payload-build-v70.log` 5,990 B SHA-256 `20a7a765735fc5308f4603bba950e775664e90120bfb4ca671e4d995d88d1f1b`。
- ADT：16,644 B，SHA-256 `3171e1126971a05b6f6697669335f031cfd528e0de02ed7c65b61b608da2f870`；root-matching XML SHA-256 `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`；trustcache 89,080 B `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`（3 modules/3708 entries）；ramdisk 1,085,568 B `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`（44 GiB packed）。
- `v70/verify-v70.log` 1,432 B SHA-256 `4ab41d2c3de37167e8211844bf603aad984e294f4a18e4a510dc6af867b713a3`：`verified: true`。固件 `v70/Mu-fairlady-v70.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v69 字节一致，未改）；实机脚本 `v70/run-v70.ps1` 11,887 B SHA-256 `05c7b43b8c4c67b10d27ee78fb2265d6e26bce04e618e0213fbbcec93f5861d1`（payload 守卫 `0cc43774...`）。
- Windows 下载后核对三项输入 SHA-256（payload/firmware/run 脚本）全部与 VM 一致，结果见 `v70/windows-sha256-v70-inputs.txt`（270 B，SHA-256 `709a01ebc24eee9db5076f1b5086bf4ceef54a00e19a5d1840598138773319ee`）。

## 6. 实机记录（唯一一次 RAM-only）

- **唯一一次实机**：Windows `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v70\run-v70.ps1`，2026-12-23 13:08:05.020 CST 开始（UTC 05:08:05）；`adb reboot bootloader` 13:08:05.565 发出、13:08:11.084 exit0；bootloader 13:08:19.923（8.8s）；`fastboot boot Mu-fairlady-v70.img` 13:08:20.202 exit0；`fairlady-uefi` 13:08:47.386（27.2s）；`fastboot stage` v70 payload 13:08:52.893 exit0；`oem ramdisk` 13:08:52.953 exit0；13:10:53.400（120.45s）经常驻 loader 发 `oem reboot` exit0；13:11:06.139（133.17s）Android ADB `3B164G01TZH00000`（`product:PLZ110 model:PLZ110 transport_id:4`）回连；`rebootSent=True resetSeen=True resetAt=133.1669222 captures=104`，脚本 exit0，总耗时约 181.1s。仅 `adb reboot bootloader` / `fastboot boot` / `fastboot stage` / `oem ramdisk` / `oem live-log` / `oem screenshot` / `oem reboot`；无 flash/erase/UFS/GPT/unixnu/NVRAM 写，无 `set_active`。
- **采集**：96 份 live-log（001–096，elapsed 0.921–118.132s）+ 8 张 BMP（9,630,774 B each，1216×2640×24bpp）+ `fastboot_v70.log` 50,704 B + `run-v70-console.log` 50,371 B + `run-v70.ps1` + `windows-sha256-v70-inputs.txt` 共 108 文件；`v70/windows-sha256-v70.txt` 108/108 OK；原始 zip `v70/evidence-v70-windows-120s.zip` 343,402 B SHA-256 `636365ebd22c185e3f8552e78d038de59639dc78405749061c4b843e759c69be`。
- **内核存活与错误检索**：96/96 `panic=0`。末份 `v70_live_log_096_119p2s.txt`：`heartbeat=26474 stage=479 stage_count=1628 panic=0 fault=8281 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.132s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；`panic_reason=V68 W68=1 e=0 p=5 b=8806 s=8806 r=1`；`fault kind=0 result=0 esr=0 elr=0 far=0 spsr=0 hk=8281 vf_ok=5566 vf_fail=226 fast_ok=2489 recover_ok=0`。全部 96 份日志中 `FBSDisplayMode`、`CASecureIndicatorLayerInvalidName`、`Invalid indicator name Camera`、`uncaught exception`、`preferredScale` 命中 **0**。
- **ExclaveOS patch 直接证据限制**：已保存的 96 份 live-log 与 8 张 BMP 中均未找到 `S6.27 EXO_*`、stage 652/653/656/657 或屏幕 `FAIRLADY XNU V70 EXCLAVEOS` 文本。原因：首份捕获 elapsed 0.921s 仍为 `S1 START_ENTRY`；第二份 elapsed 2.639s 已 `stage_count=501`，stage ring 的 last-48 从 `#458 (+2.001s)` 开始，中间约 500 条 S6.27 事件（SIGS_OK/OCACHE/PREAD 等高频事件）覆盖了 patch 的瞬态 marker。**因此“patch 成功返回且 4 个 probe 可见”的直接 marker 未被留存证明；只能记录为未直接观测，不伪造成功日志。** SpringBoard 不再出现 v69 的 Camera NSException、存活延长并短暂绘制原生 UI 元素，是支持性行为证据，但不能替代直接 marker。
- **进程时序（从全部 live-log 的 SP/EX 唯一事件聚合；高频事件导致部分 spawn/exit 未落入 last-48 环）**：
  - `watchdogd`：`SP 53` +4.166s → `EX 53 0` +9.806s；`SP 203` +28.891s → `EX 203 0` +50.051s；`SP 228` +50.156s。
  - `backboardd`：`SP 62` +4.179s；`EX 181 6` +48.930s（`EX` 名 backboardd、rv=6）。+49.93–50.00s 与 +51.4–54.46s 仍见 `B.IORegistryEntryPro backboardd` 等 I/O 查询，说明其后仍有 backboardd 进程在运行，但对应新 `SP` 事件被高频环覆盖，PID 未留存。
  - `chronod`：`SP 107` +7.255s → `EX 107 9` +59.396s（存活约 52.1s；v69 为 +47.814s）；未见 stderr 异常文本。
  - `SpringBoard`：`SP 186` +20.577s；+23.111/+23.347/+24.516/+24.581/+25.982/+25.984s 的 stderr 环（stage=664）仅有时间戳与 `objc[186]: Class ... is implemented in both ...` 重复类警告（`ReplayKit`/`AudioConferenceControlCenterModule.bundle`、`MobileStoreDemoKit`/`StoreDemoPlugin.servicebundle`），**没有** `CASecureIndicatorLayerInvalidName`/`Camera`/其它 uncaught exception。`EX 186 9` +49.996s（SIGKILL，首实例存活约 29.42s；v69 为 rv=6 异常退出）。`SP 234` +51.944s 第二次启动，至 118.132s 未见 `EX 234`（累计存活约 66s）；+53.519/+53.737s stderr 仅有截断时间戳/进程前缀片段（`r=9` 原因尚未定）。
  - `CommCenter EX 93 9` +70.306s、`configd EX 38 9` +70.310s；+56.35s、+56.71s、+59.32s 三波大量 daemon `rv=9`/`f` 退出；`SpringBoard 186` 的 SIGKILL 比 `watchdogd 203` 退出 0（+50.051s）早约 55ms，但二者因果关系未静态证明，不能仅据时间邻近断言 watchdogd 所杀。
- **屏幕证据（8 张 BMP 转 JPG，见 `v70/evidence-v70/runtime/`）**：
  - 2.0s：`FAIRLADY XNU V31 / ULTRA-EARLY SCREEN MARKER` 早期诊断占位界面（非正式 UI）。
  - 16.5s：黑底白色 Apple logo，无进度条；底栏显示 `V31 LOGO MODE S6.36 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING` 占位文本（下方诊断 stats 行）。
  - 31.6s：Apple logo 消失；除底部诊断 stats 行（y=2514..2534，6,096 非黑像素）外全黑。
  - 47.7s：**首次出现由 SpringBoard/窗口系统绘制的真实 UI 元素**——右上角电池轮廓+红色低电量条、底部居中白色 home indicator 横条、右下角圆形 “i” 信息按钮；无 Apple logo/占位标题；底部仍叠有早期诊断 stats 行。画面不是完整锁屏/桌面（无时间、日期、文字或壁纸），但已不再是早期 V31 占位帧。
  - 62.1 / 77.2 / 93.3 / 107.7s：主区域仅屏幕中心 62×62 px 静态旋转菊花（bbox 577,1289–639,1351）+ 底部诊断 stats 行；相邻帧主区（y<2500）逐像素完全相同，差分仅发生在底部 stats 行（348/344/288 像素，bbox y=2520..2534）。**菊花未观察到动态旋转**；第二次 SpringBoard 未输出锁屏/桌面。
  - 判据：**FBSDisplayMode 断言未复现；V31 LOGO MODE 主占位画面已消失，首次出现 SpringBoard 原生 chrome（电池/信息按钮/home indicator），可记为“真实 UI 渲染开始接管但未稳定”；仍不是完整锁屏/桌面，触控未验证。**
- **归档限制**：ExclaveOS marker 未直接留存；`preferredScale` 精确值未在 v70 日志直接打印；SpringBoard pid186 约 29.4s 被 SIGKILL 的触发者未定；backboardd EX181 rv=6 原因未定；静态菊花不证明 rendering 持续；底部诊断行仍覆盖屏幕，需后续隐藏；以上均不得表述为已进桌面/触控可用。

## 7. 归档与双端同步

- VM 归档：`docs/2026-12-23-v70-exclaveos-silmanager.zh.md`、`porting.toml`、`HANDOFF.md`、`v70/evidence-v70/runtime/runtime_result.json`、`v70-runtime-manifest.csv`、8 张 JPG、`v70_screens_contact.jpg`（92,066 B，SHA-256 `ad0ce287b6ce7062c2c19ecadfccd2db0fe6c20169d3181de7cd86e525eeed0c`）、末帧 `v70_screen_087_107p7s.jpg`（63,370 B，SHA-256 `22fad374782dc5585770d7663c08b3cb66ee36b517a345d1dc6f2234e07fc7ae`）、`v70/manifest-v70.json`、`v70/SHA256SUMS-v70.txt`、`v70/static-checks.log`、`v70/final-checks.log`。
- Git：真源 VM `/home/user/build/unixnu-fairlady`，branch `bringup/m0-build-chain`；大文件（img/macho/zip/bmp/jpg/evidence）不入 Git；Windows 无 git 属已知环境限制，以 VM/CI 为准。
- Windows 原始运行目录：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v70\`（108 文件，含 96 live-log + 8 BMP；zip `v70-evidence-windows-120s.zip` 343,402 B）。
- 首版归档 Git：VM commit `a42e986`（archive CI, single RAM-only run, and ExclaveOS graft evidence），已推送 fork `bringup/m0-build-chain`（`c0a6435..a42e986`）。
- 双端同步（2026-12-23）：VM 生成 `v70/sync-v70-text.tar.gz`（551,968 B，SHA-256 `74128cf192c6be5727f8b944e6c1dd8f52d548a05495a0e6a08cae4518cf831a`）与 `v70/sync-v70-sha256.txt`（2,033 B，SHA-256 `65cd590c9042df1da9a64cd089eeac3dc60d9c32700bc653a1b29c6b7615f838`）并上传 CDN（tar `https://aka.doubaocdn.com/s/nlIPj97PCI`、sha 列表 `https://aka.doubaocdn.com/s/dI61C3HzlC`）；Windows 下载到 `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v70\sync\` 解包，tar/sha 列表哈希一致，21/21 项文本 SHA-256 MATCH（含 docs/porting/HANDOFF/patch 0031/CI JSON/runtime_result/CSV/contact sheet/末帧 JPG 等）；Windows 原始运行目录 108/108 项证据按 `v70/windows-sha256-v70.txt` 复算全部 MATCH；回执 `v70-sync-sha256.txt` 记录 `SYNC_SUMMARY ok=21 bad=0`、`RUN_108_SUMMARY ok=108 bad=0`。追加本同步记录后重新生成 runtime CSV/manifest/SHA256SUMS 并重跑 final-checks，随后最终提交并再次同步更新后的文本包。

## 8. 结论与下一最小动作

- **v70 结论（阶段 A/A→B）**：ExclaveOS synthetic 目录链 + OS `SILManager.framework` alias patch 已合入、CI success 并完成唯一次 RAM-only 实机；120s 无 panic、自动 `oem reboot` 回 Android；`FBSDisplayMode` 与 `CASecureIndicatorLayerInvalidName`/`Camera` 均未复现；SpringBoard 首次启动存活明显延长并输出原生 UI chrome（电池、信息按钮、home indicator），主画面不再停留在 V31 LOGO MODE 占位。但 pid186 在约 29.4s 被 SIGKILL，pid234 重启后屏幕只剩静态菊花、没有动态刷新；无完整锁屏/桌面，触控未验证。ExclaveOS marker 因 48 槽环形缓冲未直接留存，需记录为间接行为证据而非直接 marker 证明。
- **下一最小动作（v71，先静态后 CI，再最多一次 RAM-only）**：
  1. 静态反查 SpringBoard pid186 在 +49.996s 被 SIGKILL(rv=9) 的触发者：优先核查 launchd job watchdog 超时/TCC/SpringBoard 初始化阻塞，及 backboardd EX181 rv=6、+56.3/+56.7/+59.3s daemon 批量 rv=9 与 watchdogd 的因果链；把 exit/signal 归因与完整错误写进只读遥测，避免仅靠 last-48 环丢失。
  2. 为关键阶段 marker 增加**持久化**（不只在 last-48 ring）记录或启动前/后独立标记窗口，确保 v71 能直接读到 `EXO_SYNTH_OK`/`EXO_VISIBLE`/`S6.27 DATA_READY`，不再由高频事件覆盖。
  3. 解决 SpringBoard 第二次卡在静态菊花/不刷新：定位是 backboardd 重启后渲染/合成未恢复、launchd job 等待、缺失服务/XPC/entitlement/sandbox，还是 GPU/CoreAnimation 栈未接通；待无异常并动态刷新后，再隐藏/停止 V31 早期诊断占位行。
  4. 保持 RAM-only 与全部硬约束；不改 GPT/UFS/unixnu/NVRAM、不 flash/erase、不改厂商 PE32、不跳 fail-closed 门禁；静态闭环 + CI success 后再做最多一次实机；触控按阶段 D 另做，本轮未验证。
- **是否需要用户操作**：否。设备已自动回 Flyme/ADB `3B164G01TZH00000`；无需强重启/插机/拍屏/授权。
