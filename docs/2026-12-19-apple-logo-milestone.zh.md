# 苹果标 / 启动进度里程碑（AA616_P_7_A0020，1216×2640）

日期：2026-12-19；状态：**代码已编入 xnu-12377.121.6 正式源内核；Actions run 50478888204 (head e5e3d46) success，产物 v19/Mu-fairlady-payload-v19.img 与 run-v19.ps1 已就绪；已做一次实机内存诊断（仅见 DarwinBoot 日志/绿条/交接，未观察到 XNU 苹果标或 BootProgress，不推断显示成功）**。不改厂商 PE32，不写内置存储。

## 最新构建与产物（2026-12-19 run24）

- Actions run 50478888204（run_number 24，head `e5e3d46b378c90fc83e59e5910455f6d768bae19`）**success**，全部门禁实际通过（iOS 26.6.2 23G90 资源、XNU source lock、NativeUfs/SMMU/AMFI、panic-entry host gate、payload contract）。
- 内核 `kernel.macho` 21,120,600 B sha256 `b7e86b2977a9879d9ed454a399f2e6314e9496ed4b286932ba97dcad9ebb0165`，`loadable=true / runtime_qualified=true / instruction_relocation_complete=true / device_runtime_tested=false`；含 `Darwin Kernel Version 25.6.0`、`xnu-12377.121.6`、marker `fairlady AA616_P_7_A0020 1216x2640 GOP BootProgress GopFramebuffer synaptics-s3910` 与 NativeUfs 标记。
- 新增 `osfmk/kern/debug.c` 的 `boot_progress_panic` 调用与 `bsd/dev/fairlady/fairlady_panic.c` bridge，`panic-entry.py` 适配 annibale 新版 panic wrappers 并通过真实 XNU panic/with_options/with_data 主机门禁。
- `v19/Mu-fairlady-payload-v19.img` 188,743,680 B（180 MiB）sha256 `c0c2ecaad7cf08a1ab769a568ecbb9aa76e1d7c1e3d68a3675dee6f0092117d9`，`v19/run-v19.ps1` 沿用 v11 固件 boot → stage → oem ramdisk 流程；**无完整根/桌面用户态，预期在苹果标/早期启动后 mountroot 失败或 panic，只作苹果标/诊断验证**。
- 未实机：尚无 v19 拍屏/oem log/screenshot，不能声称苹果标、GOP scanout 或触控在工作。

## 已做

1. `tools/gen_fairlady_logo.py` 生成 64×80 1-bit Apple 形 mask（2226 亮像素）→ `xnu12377/files/osfmk/console/fairlady_logo.h`；预览：`resources/fairlady-apple-logo-preview.png`（仅形状预览，不是实机截图）。
2. `xnu12377/patches/0001-fairlady-boot-logo-and-nativeufs.patch` 修改：
   - `osfmk/console/video_console.c`：新增 `vc_fairlady_boot_logo(uint32_t progress)`，保存/恢复 CLUT，黑底清屏，把 logo 缩放到约 192×240（小帧 96×120）居中偏上绘制，并在下方绘制轨道与进度条；保留 marker `fairlady AA616_P_7_A0020 1216x2640 GOP BootProgress GopFramebuffer synaptics-s3910`。
   - `pexpert/arm/pe_init.c`：在 `PE_init_iokit()` 的 `pe_prepare_images()` 后调用 `vc_fairlady_boot_logo(18)`，让正式配置内核一进入 IOKit 初始化就尝试出苹果标和 18% 初始进度。
   - `bsd/conf/files`：加入 `bsd/dev/fairlady/IOBlockStorageDevice.cpp` 与 `NativeUfs.cpp`，保留 NativeUfs 3 个板级补丁（power-on、SMMU window `0xd0000→0x100000`、HIBERN8 exit）。
3. 显示参数（来自 PLZ110 OTA DTB 与 board）：面板 `AA616_P_7_A0020`，1216×2640，32bpp GOP framebuffer，pitch 4864 B（0x1300），一帧 12,840,960 B（0xC3F000）。UEFI GOP 交接目标为 XNU `BootProgress` / `GopFramebuffer` 路径；当前补丁是在 XNU 内核控制台绘制（通过既有 `vc_` framebuffer），**是否已接上真实 GOP scanout、能否在面板上被看到，必须实机确认，不能由代码推断**。
4. 触控配置继续保留在 `resources/fairlady-display-touch-config.json`：`synaptics-s3910`（`synaptics-tcm`）1216×2640，SPI/IRQ/pinctrl/供电参数；驱动移植未做。

## 静态验证

- 补丁对 annibale xnu26 overlay 树 `git apply --reverse --check` 通过（说明与 annibale 改动无冲突；曾在 pristine XNU 上正向 apply check 通过）。
- `xnu12377/patches/0001-...patch` / `xnu12377/files` 已提交到 fork `edaa3c98a4f25d30843589d0b4869ca69707da67`；`.github/workflows/xnu.yml` 的 Prepare 与 Verify 门禁检查 logo marker、panel marker、NativeUfs 源与 11 项资源。
- 本地 `tools/qualify-fairlady-xnu12377.py` 要求真实 Mach-O 内含 `Darwin Kernel Version 25.6.0`、`xnu-12377.121.6`、logo marker 与 NativeUfs markers，否则 fail-closed。2026-12-19 修正解析：`LC_SEGMENT_64` 偏移 16、`LC_DYSYMTAB` 72 字节/`<18I>`（extreloff=14/nextrel=15/locreloff=16/nlocrel=17）、跳过 debug STAB 后统计 undefined（旧内核实测 0）、`instruction_relocation_complete` 检查无 dyld fixup 且 `nextrel==0` 并验证本地重定位均为 unsigned 8-byte 数据重定位。提交 `9324211`；对 gh-run-14 旧 prelink 内核实测 loadable=true、instruction_relocation_complete=true、runtime_qualified=false（仅结构性校验，不是目标内核合格声明）。

## 实机测试步骤（需用户确认且设备连接；仅内存测试，不写 UFS）

1. 确认 v11 固件 `Mu-fairlady.img` 与 SHA-256 `91974f659c0655c7ca259972f5e693f072703aa9784319328ea7f41abc36c494`；v17 基线保留。
2. Android 正常连接后：`adb reboot bootloader` → `fastboot boot Mu-fairlady.img` → 等 v11 UniXNU 菜单 → `fastboot stage <新 payload.img>` → `fastboot oem ramdisk` → 观察屏幕/拍照 → `fastboot oem log` / `oem screenshot` 取证据。
3. 预期：若 GOP framebuffer 交接与 XNU 控制台初始化成功，屏幕在早期显示苹果形图案与进度条；若停在 UniXNU 菜单或显示请求/异常，按原样拍照并归档，不推断成功、不反复重试。
4. 结束 `fastboot reboot` 回 Android；全程不 flash/erase/format/写 GPT 或 UFS 分区。

## 仍缺

- 实机确认 XNU 能拿到正确的 1216×2640 GOP framebuffer、pitch 与 panel scanout/backlight；
- `BootProgress` / `GopFramebuffer` 原生路径与 `vc_` framebuffer 的绑定细节若与当前假设不同，需要按实机日志修正；
- S3910/GeniSPI 触控驱动、GPU zap/libannibaleair、完整 UFS/APFS 根（另行批准）；
- 没有实机照片/日志之前，`device_runtime_tested=false`。

## 2026-12-19 晚补充：v19 静态显示交接审计与 v11 兼容重打包

- 原始 `v19/Mu-fairlady-payload-v19.img` 的 FAT 只有 `unixnu.toml`、`kernel.macho`、`kernel.macho.adt`，缺 v11 固件所必需的 `UniXNU.efi`/`DarwinBoot.efi`；不要直接用原始 v19 镜像跑 v11 诊断。保持原镜像不动，另生成同内核的 `v19/Mu-fairlady-payload-v19-v11compat.img`（sha256 `d4ba051ee7dfc7f030ad5b9453c760715a61f42275d55f3ccf06d34de989ceef`）并已更新 `v19/run-v19.ps1` 校验该哈希；ADT 与原始仅 `random-seed` 不同。
- 静态符号核对：`_vc_fairlady_boot_logo` VM `0xfffffff0075234d0` / RVA `0x51f4d0`；`_PE_init_iokit` `0xfffffff007bfe0e0` / `0xbfa0e0`；`_boot_progress_panic` `0xfffffff007aa0598` / `0xa9c598`。v19 内核**未链接** `drivers/BootProgress/BootProgress.c`，无 `_boot_progress_bind/putc/stage/active`，无真实 `GopFramebuffer`；`zzz-boot-progress.patch` 未应用。当前实际路径是 UEFI GOP → `boot_args.Video` → `vinfo/video_console` 的 `vc_fairlady_boot_logo`，不是完整 BootProgress/GopFramebuffer 驱动；能否在 AA616_P_7_A0020 1216×2640 面板上看到必须实机拍屏确认。
- 只读捕获/分析脚本：`tools/analyze_v19_capture.py`（本地 log/BMP/photo 归档分析）；运行 `v19/run-v19.ps1` 后执行 `python tools/analyze_v19_capture.py --dir v19 --json-out v19/capture-analysis.json`。`oem screenshot` 仅 UEFI GOP 缓冲快照，实体屏照片才是 XNU 显示证据。设备未连接，本轮未运行，不推断苹果标已显示。


## 2026-12-19 20:06 实机记录：仅 DarwinBoot 交接，未见 XNU 苹果标

- 设备 `3B164G01TZH00000` 在 bootloader fastboot 下按 `v19/run-v19.ps1` 执行一次（未 flash/erase/写 UFS）：
  - `fastboot boot Mu-fairlady.img` 成功，`fairlady-uefi` 28.6 s 后出现；
  - `fastboot stage Mu-fairlady-payload-v19-v11compat.img`（180 MiB）成功（5.088 s）；`fastboot oem ramdisk` 成功（0.035 s）；
  - 随后 `fairlady-uefi` 间歇出现并最终消失，1.79 s 时 `oem log`/`oem screenshot` 均在 1200 ms 超时，未生成 `v19_oem_log_*.txt`/`v19_screen_*.bmp`；20:06:53 最终 adb/fastboot/PnP 均为空。
  - 归档：`v19/fastboot_v19.log`（Windows 项目目录，sha256 `57fa8c48aa56333524e511c5aa9ec20b56d3a9cf0ddc7ee51d9658c6ff1bbe23`）、`v19/v19-capture-analysis.json`（triage=`no_capture`）。
- 用户实拍照片已归档 `v19/v19_photo_real_device_20261219.webp`（1,791,614 B，3024×4032 WebP，sha256 `87f00f3d7e5568113334e3292c6c34db79bc341f1990197e761ecc7cf872b252`）。照片中屏幕仍保留 UniXNU 0.1.0 菜单/倒计时/蓝色高亮框的旧帧，其上叠加 DarwinBoot 日志：
  - `DARWINBOOT: video base=0xFC300000 display=1 row=4864 width=1216 height=2640 depth=32`
  - `DARWINBOOT: inputs validated; exiting boot services`
  - `DARWINBOOT: hand-off to the kernel`
  - 另可见 `entry words 140000ED D503201F D503201F D503201F`、`CurrentEL 1`/寄存器、`ID_AA64MMFR0_EL1 ... 4 KiB granule supported`、顶部 DarwinBoot 绿条，以及 UEFI 侧重复 `tz_armv8_smc_call failed, TZStatus=0xFFFFFFFF SmcId=0x2002201`、`DBI dump table info not found, Status=(0x0)` 等日志。
- 结论边界：绿条与 `inputs validated; exiting boot services` 只证明 DarwinBoot 入口交接代码已执行并接受 1216×2640/row 4864/32bpp 的 GOP 参数（与 `docs/zh/porting/soc-porting.md` 的说明一致），**不等于 XNU 已运行**。照片中**没有** XNU 苹果形 logo/进度条/BootProgress 文本或 XNU panic 输出；OS 屏幕显示的是旧 UEFI 帧残留，不能声称苹果标或 XNU 显示路径成功。`v19/kernel.json` 的 `device_runtime_tested` 继续为 `false`。详见 `v19/v19-real-device-record-20261219.txt` 与 `docs/2026-12-19-v19-static-audit.zh.md` §7。


## 2026-12-19 v20 超早期屏幕 marker（代码已落盘，未构建/未实机）

- v17 能在屏幕输出 XNU PANIC 是因为链接了 `drivers/BootProgress`（`_start` 直接写 GOP framebuffer、扩展 TTBR0 映射、panic 前真实 `boot_progress_panic` 画屏）；v19 不应用 `unixnu-source-kernel.patch`、不编译 `drivers/BootProgress`，`serial=0` 下 annibale kprintf 写 RAM loader log，`vc_fairlady_boot_logo` 又在很深的 `PE_init_iokit` 才执行，所以 handoff 后早期阶段没有任何屏幕输出。
- 已新增 `xnu12377/files/osfmk/console/fairlady_early_screen.c` 与 `xnu12377/patches/0002-fairlady-v20-early-screen-markers.patch`，并更新 `tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml` fail-closed 门禁（保留 11 项资源、source lock、NativeUfs、qualify/payload 门禁）：
  - `_start` 汇编先向 GOP framebuffer（`boot_args.Video.v_baseAddr`，0xFC300000）画 48×48 品红块，再切早期栈调用 freestanding C 清屏画 `FAIRLADY XNU V20` + `S1 START_ENTRY`；
  - `start_first_cpu` 在 bootstrap 映射后调用 `fairlady_early_bootstrap_map` 补缺 framebuffer 的 TTBR0 恒等映射（已有映射不动）；
  - `arm_init` 画 `S2 ARM_INIT`、`PE_init_platform` 前画 `S3 PE_PLATFORM`、`arm_vm_init` 前画 `S4 PRE_VM_INIT`、`PE_init_iokit` 前画 `S5 PE_IOKIT`、`vc_fairlady_boot_logo` 前画 `S6 LOGO_CALL`、`vc_fairlady_boot_logo` 清屏后画 `S7 LOGO_BODY` 再绘苹果标/进度条。
- 详细 v17/v19 对比、ABI/boot_args 核对、dram_size/owned_memory_size 差异告警和 marker 分流表见 `docs/2026-12-19-v20-early-screen-static-audit.zh.md`。本机仅完成 patch apply check 与 host C 语法编译；**v20 尚未触发 Actions、未实机、不推断苹果标或 panic**。
