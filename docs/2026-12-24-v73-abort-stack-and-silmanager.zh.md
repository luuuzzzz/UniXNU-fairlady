# v73：SIGABRT 用户栈遥测、backboardd 崩溃符号化与 SILManager / IOSAManager 定位（2026-12-23/24）

## 1. 当前阶段/假设

- **阶段 A（RunningBoard/SpringBoard/backboardd 退出链）**。v73 在 v72 exit journal/2048B stderr 基础上，为关键进程 SIGABRT 增加 PC/LR/SP/FP + 16 帧 FP 回溯（`copyin((user_addr_t)fp, pair, sizeof(pair))`），并注入首启 CA 偏好（`CAEnableDeepFramebuffer=False` 等）。假设：backboardd 自 SIGABRT 与 display/SIL 路径相关，先用用户栈定位具体 abort 点。
- **硬约束**：RAM-only；不写 GPT/UFS/unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商 PE32；不手改 `kernel.json`/`payload.json` 资格；不绕过 fail-closed 门禁。
- **传输流程调整（用户 2026-12-24 明确）**：云 Mac 上行约 200KB/s，不再回传 167MB payload；只回传压缩 kernel/差分补丁、kernel json、build/verify log、补丁；VM 本地用同一 kernel + payload-root/ADT/FAT/Data seed 组装 payload 并核对 SHA-256/manifest。v73 首次采用云 Mac 生成 411KB bsdiff + VM 本地重建 kernel、VM 本地组装 payload；后续沿用 zstd/xz 全量或 bsdiff/zstd --patch-from 差分，仅大改回退全量。

## 2. 静态/反汇编结论（v73 dyld cache slide = 0x1b908000）

- slide 由三帧闭合确认：PC `0x24e81c1d0` → libsystem_kernel `__pthread_kill` stub；LR `0x1fe7a17dc` → libsystem_pthread `pthread_kill`（0x1e2e996d0，内部发 SIGABRT 后返回 0x1e2e997dc）；frame2 `0x1aa9e2fcc` → libsystem_c `abort`（0x18f0daf38，`bl pthread_kill` 后 sleep(10000)）。
- **backboardd pid62/pid238**：frame3 均为 QuartzCore `sil_mgr_instance`（0x1840f2c70..0x1840f336c）内 `0x1840f31e0`，abort 调用点 `0x1840f31dc bl abort`；相邻日志字符串 `0x18428aa73` = `"CoreAnimation: Failed to create SILManager, aborting..."`。调用链来自 IOMFBServer/vsync/Server::render_for_time。
- **`sil_mgr_instance` 逻辑**：先检查 7 个 SILManager 弱符号槽（0x1ee62c000+0xf48..0xfd8）非空；随后 `std::async` 调用 `0x1840f3504`，以 `SILManagerCreate`（0x26d407cf0，弱 stub 0x186bea960）传 `NSDictionary` 创建选项；返回 NULL（x21==0）即 0x1840f3188 失败分支 → 记录 `Failed to create SILManager, aborting...` → abort。
- **`SILManagerCreate` 逻辑**：`[[SILManifest manifest].indicators count] == 0` 即返回 NULL（`manifest` selector、`indicators`、`count` 已由 dylddata selref 解析）。`SILManifest manifest`（closure 0x26d42aacc）通过 Swift `FileManager.contentsOfDirectory` 枚举 `resolvedManifestDirectory`（0x26d43cd9c）返回的两个硬编码目录：`/private/preboot/Cryptexes/ExclaveOS/System/ExclaveKit/System/Library/PrivateFrameworks/SILManagerAssets.framework/` 与 `.../Frameworks/SILManagerComponent.framework/secureindicatorassets/`，读取 `cam_mic.plist`/`cam_mic.bin` 与 `cursor.plist`。本机由 v70 patch 用 `kern.apfs_synthetic` 合成目录链并 alias 到 `/System/Library/PrivateFrameworks/SILManager.framework`（OS 卷根，tree 已确认含 cam_mic.plist/bin、cursor.plist/bin、Info.plist，无独立二进制，框架在 DSC）。**为何 `indicators.count==0` 尚未直接证明**：可能原因包括 alias 创建失败/跨卷 ENOTSUP、alias 后的原路径 identity 变化、Swift FileManager 对 synthetic/alias 目录的 stat/readdir 失败、backboardd sandbox 拒绝读取 `/private/preboot/Cryptexes/ExclaveOS`、Info.plist/Bundle 解析失败等；v70 marker 被 ring 覆盖未留存，需 v74 直接 boot journal/open 遥测。
- **backboardd pid279**：frame3 `0x19f982c48` → QuartzCore `CA::IOSAManager::create_new_iosa_manager(__CFRunLoop*)` 0x18407aa0c..0x18407ac7c 内 `0x18407ac44 bl abort`；入口 `cbz x21, 0x18407abf4`，x21(runloop)==NULL 走日志字符串 `0x184287757` `"CoreAnimation: Invalid runloop"` 后 abort。栈：`Display::copy_iosa_manager` ← `IOSurface::copy_iosurface` ← `IOMFBDisplay::copy_surface` ← `IOMFBDisplay::finish_update`/`finish_update_`/`Display::update_clones`/`Server::render_for_time`（含 `Server::replay_render`）；stderr slot `[st56:IOServiceMatching failed for: AppleM2ScalerParavirtDriver]`。与 GPU/IOSurfaceAccelerator/display runloop 初始化相关，v74+ 处理。
- **60.7s launchd SIGTERM**：`EX runningboardd 28 rvf xh0 ns2 cf f0 sp1 sn=launchd` ≈+60.703s、`EX SpringBoard 283 rvf ... sn=launchd` ≈+60.779s；之后无 runningboardd/SpringBoard，>60.5s 起大量 daemon code 9/0/f 退场；触发原因未静态证明（时间在第三次 backboardd abort 后约 2s，疑崩溃循环/watchdog 策略）。

## 3. 最小修改与构建/门禁

- 补丁 `xnu12377/patches/0035-fairlady-v73-prefs-and-abort-stack.patch`（SHA-256 `7e9e512ffecff6dfd331fdfc7603e755766e5236f91e48f126cf4415658b68a0`）：`kern_sig.c` SIGABRT 路径调用 `fairlady_v73_note_abort_stack`，`osfmk/arm64/status.c` 提供 `fairlady_v73_user_frame`，`kern_exec.c` 以 `copyin((user_addr_t)fp, pair, sizeof(pair))` 逐帧读取最多 16 帧并写 `|BT ... pc... lr... sp... fp...`；首启偏好 `CAEnableDeepFramebuffer=False` 等。
- 云 Mac `fairlady-m4`（M4 16GB/macOS 27.2.1/Xcode 27.2/`/opt/homebrew`）本地构建通过，未触发 GitHub Actions。最小回传 `v73-minimal.tar.gz` 464KB（bsdiff.gz 411KB、json、build log xz、0035 补丁、构建脚本）。
- VM 本地从 v72 kernel 应用 bsdiff 重建 `v73/kernel-v73.macho` 139,157,656 B SHA `afce8d4e277fc8bf8d49be7b5af7799716eecadb7df3d7d67a90ff1033b3c160`；`kernel-v73.json` SHA `574e1cca7e0f3e1beb362fbc642d00973f50bed46c14cfac1a1ff38df4ab0e2e`，`loadable/runtime_qualified/instruction_relocation_complete=true`、`device_runtime_tested=false` 原样未手改。
- VM 本地组装 payload：`v73/payload-root` 副本 + 外部原始 `owner-data-44gib.dbr`（1,085,568 B `de31befd...f6ed`）与 `kernel.macho.trustcache`（89,080 B `ff0ed48a...ee1c`），`--ramdisk-name owner-data-44gib.dbr`；产物 `v73/Mu-fairlady-payload-v73.img` 167,772,160 B SHA `bd68195807d15c32cb008c76e3537f708b8a1ad5546196e712ecedaf6e260a8a`，content_bytes 140,470,219；ADT 16,644 B SHA `0214341a...6672`；`payload-v73.json` SHA `0334e682...b5a5`；`verify-v73.log` SHA `3402b537...a930`，`verify-v38-final-payload.py` RC=0、`verified: true`。固件 `Mu-fairlady-v73.img` 3,313,664 B SHA `2de26c5d...0f13d0` 字节与 v72 一致。

## 4. 实机记录（唯一一次有效 RAM-only）

- Windows `C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v73\`；首次调用因 ADB 列表瞬时为空 exit 12 `ABORT: phone neither in adb nor in bootloader fastboot`（未进 bootloader/stage/ramdisk，不算实机）；第二次成功：`adb reboot bootloader` → 约8.7s fastboot；`fastboot boot` OK；约27.1s 见 `fairlady-uefi`；`fastboot stage` 4.85s OK；`oem ramdisk` 后 120s 观察 93 份 live log、8 张全屏 BMP；120.25s `oem reboot`；133.12s Android ADB 回连，`Flyme 12.7.0.0A` / `PLZ110` 正常恢复。
- 末份 live header：`panic=0 fault=10986 stage=479 stage_count=1851 banner=0 last_label=S6.30 XR 38 2 9 substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1 screen_ready=1 fb=1216x2640 row=4864 elapsed=118.432s`。
- 退出链（Windows 证据 `v73\v73_live_log_*.txt` / `fastboot_v73.log`）：
  - backboardd pid62 约 +27.617s `EX 62 6` self-SIGABRT；RunningBoard pid28 以 `explanation:/usr/libexec/backboardd respawn reportType:None maxTerminationResistance:Interactive` SIGKILL SpringBoard pid27（`TM TSpringBoard 27 Crunningboardd 28 sg9 ns15 c0 f5`）。
  - backboardd pid238 +35.222s spawn、+36.988s `EX 238 6`；SpringBoard pid242 +36.402s spawn、+46.490s `EX 242 9`；backboardd pid279 +46.262s spawn、+58.704s `EX 279 6`；SpringBoard pid283 +46.782s spawn。
  - 约 +60.703s `EX runningboardd 28 rvf ... sn=launchd`；约 +60.779s `EX SpringBoard 283 rvf ... sn=launchd`；~60.5s 起 chronod 102/ReportCrash 173/PosterBoard 285 等 code 9/0/f 退场；~60.8s 后无新 SpringBoard/runningboardd。
  - 三次 `|BT` 用户栈已符号化（见第2节）；pid62/238 为 `sil_mgr_instance` `Failed to create SILManager`；pid279 为 `create_new_iosa_manager(NULL)` `Invalid runloop`，stderr 槽 `AppleM2ScalerParavirtDriver`。
- 屏幕：17.1/32.1/47.2s 仍 Apple logo；49（62.2s）起主屏全黑，仅底端 20px 诊断条（`nonblack_bbox [0,2514,1216,2534]`）；47.2→62.2s 中心区域 44,940 像素变化、bbox `[493,1111,731,1405]`（logo 消失，非 spinner）；62.2→107.6s 仅底部条 260–892 像素变化，主区无刷新；无锁屏/桌面/触控证据。

## 5. 阻塞点与下一最小动作（v74）

1. **先给 v70 ExclaveOS alias 加持久 boot journal 与 open/stat 遥测**：把 `fairlady_v70_prepare_exclaveos` 的 target lookup/逐项 alias 返回值/4 probes/两次硬编码目录 lookup 写入 `fairlady_v72` 持久 journal（覆盖前保存）；在 `open1`/`vn_open_auth` 后对路径含 `ExclaveOS` 或 `SILManager` 的打开记录进程名、errno；确认 `indicators.count==0` 的直接原因（alias 失败 / readdir / sandbox / bundle parse），再做最小修复。
2. 若 manifest 仍不可读：优先考虑将 ExclaveOS 资源提供为真实可枚举目录（不经 synthetic alias）或修正 `apfs_synthetic` 的 alias `getdirentries`/identity 支持；不改厂商 PE32，不改资格门禁。
3. 下一阻塞：`CA::IOSAManager::create_new_iosa_manager(NULL)`/`AppleM2ScalerParavirtDriver`、`IOMobileFramebuffer` display runloop 与 IOSurfaceAccelerator 服务；同步继续记录 launchd ~60.7s SIGTERM 触发原因（backboardd 连续崩溃后的 teardown/watchdog）。
4. 云 Mac 增量流程继续：只回传压缩 kernel/差分 + json + log + 补丁；VM 本地组装 payload、核对 SHA/manifest 后最多一次 RAM-only 实机。

## 6. 归档与限制

- 本文件为 v73 归档文档；Windows 原始 93 份 live-log、fastboot log、8 BMP、contact sheet、analysis json、`evidence-v73-windows-120s.zip` 仍在 Windows `v73\`，**尚未回传 VM**（传输限制下优先文本/JPG 拼图，不回传 BMP）；VM manifest/SHA256SUMS 仅列 VM 现有文件。
- 未经实机验证：锁屏/桌面/触控；本文件不声称已进桌面。