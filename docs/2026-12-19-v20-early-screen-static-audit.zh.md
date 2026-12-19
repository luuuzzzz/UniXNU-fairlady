# fairlady v20 超早期 XNU 屏幕 marker 与 v17/v19 静态对比

日期：2026-12-19；目标：iOS 26.6.2（23G90，iPhone18,3）/ xnu-12377.121.6（Darwin 25.6.0）/ annibale 用户态 / `source_only=true`、`apple_prelinked_kexts=0`、`prelink_used=false`。本轮只改代码、构建脚本与文档，**未实机、未写内置存储、未改厂商 PE32、未重跑 v19**。

## 1. 为什么 v17 屏幕上能看到 XNU panic，而 v19 handoff 后无任何 XNU 输出

v17 与 v19 的“屏幕输出”不是同一条路径：

| 项 | v17（run12，head `6e53f313...`，XNU `d8b8029511...`） | v19（run24，head `e5e3d46b...`，XNU `xnu-12377.121.6`） |
|---|---|---|
| 早期控制台 | 应用 `patches/unixnu-source-kernel.patch` 中 `zzzz-early-boot-progress.patch`、`zzz-boot-progress.patch`、`zzzz-boot-progress-panic-output.patch`、`zzzzz-root-panic-progress.patch`，**编译并链接 `drivers/BootProgress/BootProgress.c`** | `tools/build-fairlady-xnu12377.sh` 只应用 `0001-fairlady-boot-logo-and-nativeufs.patch`，**不应用** `unixnu-source-kernel.patch`，也**不编译/链接** `drivers/BootProgress` |
| `_start` 入口 | 改为 `b EXT(early_boot_progress_entry)`；保存 boot_args PA，装 `early_boot_progress_vectors`，设置独立 4 KiB `early_boot_progress_stack`，调用 `early_boot_progress_init` 直接清屏并画 S1 | 原生 `_start` 首指令 `b start_first_cpu`；无任何 framebuffer 直接写 |
| framebuffer 映射 | `start_first_cpu` 在 `bootstrap_tables_ready` 调 `early_boot_progress_map` 扩 TTBR0 恒等映射覆盖 GOP framebuffer；`arm_init` 调 `early_boot_progress_suspend` / `vm_ready`，在 `arm_vm_init` 前停用、`ml_io_map_wcomb` 重映射 | 原生 bootstrap 只映射 `[physBase, physBase+memSize]`；v19 的 `0xFC300000` 落在窗口 `0x0C0004000..0x1F0004000` 内，正常映射可写，但没有任何早期写 framebuffer 的调用 |
| 早期平台标记/输出 | `PE_init_platform(FALSE)` 后调 `boot_progress_init()`，hook `vcputc_options`/`_cnputc`/`PE_init_kprintf` 等；panic 前调用真实 `boot_progress_panic` 画整屏 “OnePlus 15T / XNU PANIC + 寄存器 + RECENT STAGES + HALTED” | 早期无 BootProgress；`bsd/dev/fairlady/fairlady_panic.c` 的 `boot_progress_panic` 是空 stub，不画屏；原生 XNU panic 走 `vcputc`/serial 控制台，但前提是已到 `PE_create_console` 之后 |
| serial=0 行为 | 不依赖 serial，BootProgress 直接写 framebuffer，所以即使 `serial=0` 也能在屏幕画 panic UI | annibale `serial_console.c` 的 `_cnputc`/`PE_init_kprintf` 在无 serial 时把 kprintf 写入 RAM `loader_log_putc`（loader log/checkpoint），**不写屏幕** |
| 苹果标/进度 | 无（v17 的 XNU PANIC 是 BootProgress 屏幕控制台/panic UI，不是 stock XNU console，也不是苹果标） | `0001` 在 `osfmk/console/video_console.c` 增加 `vc_fairlady_boot_logo(progress)`，但只在 `pe_init.c` 的 `PE_init_iokit()` 内 `pe_prepare_images()` 之后调用 `vc_fairlady_boot_logo(18)`；没有早期 BootProgress 保险丝 |
| boot 配置/ADT | v17 `unixnu.toml` 带 `initrd=Payloads/launchd.macho`（mockfs EL0 exit(22) 探针）与 `rd=md0`；ADT memory-map 有 RAMDisk/TrustCache | v19 `unixnu.toml` 无 initrd/`rd=md0`；ADT memory-map 只有 name，无 RAMDisk/TrustCache；无完整 21 GiB 根 |
| 实机可见输出 | v17 照片有 XNU panic 屏幕；因为 BootProgress 从 `_start` 就在画屏 | v19 照片只到 DarwinBoot handoff 的绿条/日志与旧 UniXNU 菜单残帧；没有 XNU 苹果标/进度/panic。**没有证据判断 v19 是 panic 还是挂死**，只知 `_start` 到能输出屏幕之间没有早期输出 |

### 静态初始化顺序（xnu-12377.121.6 + annibale 源码树核对）

1. DarwinBoot `Entry.S::DarwinEnter(x0=ArgsAddress PA, x1=entry PA, x2=owned PA, x3=owned size, x4=fb PA, x5=fb bytes)`：先涂 framebuffer 顶部 1/16 绿色条（BGRA `0xFF00FF00`），清 `SCTLR_EL1` 的 M(bit0)/C(bit2)/I(bit12)，`br x1`；`x0=0x0C292000` boot_args PA 保留到 `_start`（v19 实拍记录）。
2. `osfmk/arm64/start.s::_start` → `start_first_cpu`：解析 boot_args，建四页 bootstrap table（V=P 和 KVA 各自映射 `[physBase+offset, +memSize]`，未开启 MMU），`common_start` 设置 TTBR/TCR/MAIR 后开启 MMU，`ret` 到 KVA `arm_init`。
3. `arm_init`：`arm_slide_rebase_and_sign_image()` → `arm_static_if_init` → `PE_init_platform(FALSE,args)`（`pexpert/arm/pe_init.c:436`，填 `PE_state.deviceTreeHead/Video`、`SecureDTInit`、`pe_identify_machine`）→ `arm_vm_init(xmaxmem,args)`（`osfmk/arm/arm_init.c:597`）→ 解析 `serialmode` → `PE_create_console()`（`arm_init.c:655`，初始化 video console）→ `PE_init_printf(FALSE)` → `PE_init_platform(TRUE,&BootCpuData)`（`pe_arm_init_interrupts`）→ `kernel_startup_bootstrap()`。
4. `kernel_bootstrap_thread`（`osfmk/kern/startup.c`）：`kernel_bootstrap_log("PE_init_iokit")`（line 802）→ `PE_init_iokit()`（line 803）→ 之后才 `initialize_screen(NULL,kPEAcquireScreen)`（line ~816）。
5. `PE_init_iokit` 内：`PE_init_printf(TRUE)` → DT `/chosen/memory-map` 查找 `BootCLUT`/`Pict-FailedBoot` → `pe_prepare_images()` → `vc_fairlady_boot_logo(18)`。

由此：`serial=0` 下，在 `PE_create_console()` 之前没有任何 kprintf 上屏路径；而 `vc_fairlady_boot_logo` 直到很深层的 `PE_init_iokit` 才执行。如果 v19 挂在 `_start`/`arm_init`/`PE_init_platform`/`arm_vm_init` 任一早期阶段，或 panic 在 `PE_create_console` 之前/之后但 `boot_progress_panic` 为空 stub，屏幕都可以保持 DarwinBoot 最后一帧。`serial=0` 不是唯一原因，但它是“没有早期屏幕输出”的直接放大器。

### boot_args / 入口 ABI 静态核对

- DarwinBoot `BootArgs.h` 与 xnu-12377 `pexpert/pexpert/arm64/boot.h` 的 `struct boot_args` 布局一致：`Revision/Version` 0，`virtBase` 0x8，`physBase` 0x10，`memSize` 0x18，`topOfKernelData` 0x20，`Video` 0x28（`v_baseAddr` 0x28、`v_display` 0x30、`v_rowBytes` 0x38、`v_width` 0x40、`v_height` 0x48、`v_depth` 0x50），`machineType` 0x58，`deviceTreeP` 0x60，`deviceTreeLength` 0x68，`CommandLine` 0x6C（1024 B），`bootFlags` 0x470，`memSizeActual` 0x478，sizeof 0x480。
- DarwinEnter 传 `x0=boot_args PA`、`x1=entry PA`（Kernel.Base + Entry - Base，v19 实拍 `va=0xFFFFFFF007004000 pa=0x0C0004000`、`entry words 140000ED` EL1、4 KiB granule 支持）；`x4/x5` 仅用于 DarwinBoot 自己涂绿条，`x0` 到 `_start` 仍是 boot_args PA。入口/ABI 层面未发现与 xnu-12377 冲突。
- `deviceTreeP` 为 KVA 指针；`arm_slide_rebase_and_sign_image()` 计算 slide=`_mh_execute_header - VM_KERNEL_LINK_ADDRESS`，当前 va 正好链接基址（预期 slide=0，未实机 marker 确认）。
- **静态不一致（保留、未改）**：`board.toml [dram]` 为 `dram_size=0x80000000`（2 GiB）、`owned_memory_size=0x130000000`（4.75 GiB）；`scripts/make-fairlady-adt.py` 默认 `dram-base=0x80000000`、`dram-size=0x80000000`、`darwinboot-memory-size=0x130000000`。DarwinBoot 仅在 ADT 的 dram-base/dram-size 为 0 时才写回运行期地址/窗口，因此 v19 XNU 同时看到 `dram-base/size=0x80000000` 与 `physBase=0x0C0004000 / memSize=0x130000000`（窗口终点 `0x1F0004000`）。另外 ADT `/cpus/cpu0` 只有 `state/running/reg/device_type/compatible/timebase-frequency=19200000`，缺 `bus-frequency/memory-frequency/peripheral-frequency/fixed-frequency/clock-frequency`。`arm_init()` 在 `arm_vm_init` 前读取 `gDramBase/gDramSize` 并设置 `pmap_first_pnum`，`arm_vm_init.c` 中 `memSize > 1 GiB` 会走 `PAGE_SHIFT_CONST = PAGE_MAX_SHIFT(14)` 的 16 KiB 软件页分支。以上是否为 v19 无输出的原因，**必须由 v20 marker 实机分流**，当前不推断、不改 dram_size/owned_memory_size。
- `0xFC300000`（GOP framebuffer PA，1216×2640/row 4864/32bpp，一帧 12,840,960 B=0xC3F000）落在上述 `0x0C0004000..0x1F0004000` claimed window 内；bootstrap V=P 与 KVA 映射理论上都覆盖它，但原路径无人写该地址。

## 2. v20 超早期屏幕 marker 实现（已落盘，未实机）

### 2.1 新增/修改文件

- 新增 `xnu12377/files/osfmk/console/fairlady_early_screen.c`（freestanding，无 XNU 头依赖、无外部库调用、无 FP/SIMD（`draw_dec` 的整数 `/10` 由 AArch64 udiv 执行，不产生 libcall）；自带 5×7 字体与 16 KiB `fairlady_early_stack`）。
- 新增 `xnu12377/patches/0002-fairlady-v20-early-screen-markers.patch`，在 `0001` 之后应用，修改：
  - `osfmk/arm64/start.s`：`_start` 改 `b EXT(fairlady_early_entry)`；在 V=P/KVA bootstrap 映射完成后、`dsb ish` 前，用早期栈调用 `fairlady_early_bootstrap_map(l1_root,free_ptr,end)`（只补缺页，已有有效 block/table 映射保持不动；新 L2 页用 2 MiB block 模板 `pa | (1<<54) | (1<<53) | 0x605`，与 v17 `early_boot_progress_map` 一致；上限 `bootstrap_pagetables + 32*PGBYTES`）。新增 `fairlady_early_entry`：MMU/cache off 时先直接用 `boot_args.Video.v_baseAddr`（缺省 `0xFC300000`、缺省 row 4864）在 framebuffer 左上角画 48×48 品红色块（纯汇编，保证即使 C 失败也有可见证据），再切换到 `fairlady_early_stack` 调 `fairlady_early_entry_c(x0=boot_args PA)`；返回后恢复 `x0=boot_args PA` 跳转 `start_first_cpu`。
  - `osfmk/console/fairlady_early_screen.c::fairlady_early_entry_c`：读 boot_args 的 Video 字段（有效范围校验），清整屏为深蓝 `0xFF101820`，画顶部黄色/蓝色条与标题 `FAIRLADY XNU V20`、`ULTRA-EARLY SCREEN MARKER`、`BA=0x... FB=0x... W=... H=... DPI=32 ROW=...`，然后画第 1 条 marker `S1 START_ENTRY`；每条 stage 追加一行并更新底部 `LAST STAGE Sx` 框。`fairlady_screen_stage_kva()` 供 KVA 映射后的 `vinfo` 路径复用同一状态。
  - `osfmk/arm/arm_init.c`：`arm_init` 最早期（`arm_slide_rebase` 前）`S2 ARM_INIT`；`PE_init_platform(FALSE,args)` 前 `S3 PE_PLATFORM`；`arm_vm_init(xmaxmem,args)` 前 `S4 PRE_VM_INIT`。
  - `osfmk/kern/startup.c`：`PE_init_iokit()` 调用前 `S5 PE_IOKIT`。
  - `pexpert/arm/pe_init.c`：`vc_fairlady_boot_logo(18)` 调用前 `S6 LOGO_CALL`。
  - `osfmk/console/video_console.c`：增加 `vc_fairlady_screen_stage()` 包装（读取 `vinfo.v_baseaddr/v_rowbytes/v_width/v_height` 调 `fairlady_screen_stage_kva()`）；在 `vc_fairlady_boot_logo` 清黑屏之后、绘制 logo 之前画 `S7 LOGO_BODY`。
  - `osfmk/conf/files.arm64`：加入 `osfmk/console/fairlady_early_screen.c standard`。
  - `osfmk/conf/Makefile.arm64`：为 `fairlady_early_screen.o` 增加 `-ffreestanding -fno-builtin -fno-stack-protector -fno-stack-check -mgeneral-regs-only -fno-jump-tables -fno-lto`（防止早期 C 依赖栈保护/FP/libcall）。
- 保留 `0001` 的苹果标/`vc_fairlady_boot_logo`、NativeUfs 三补丁（power-on、SMMU window 1 MiB、HIBERN8 exit）与 `synaptics-s3910` 配置/触控移植计划；未改 `dram_size/owned_memory_size`、未改 GOPS/ADT、未改厂商 PE32、未写 UFS。

### 2.2 构建/门禁接入

- `tools/build-fairlady-xnu12377.sh` 在首次检出时复制 `xnu12377/files/` 后依次 `git apply 0001...patch`、`git apply 0002-fairlady-v20-early-screen-markers.patch`；原有 `xnu.yml` 的 11 项资源核验、source lock、NativeUfs/SMMU/AMFI、panic-entry host gate、payload contract、qualify 脚本全保留。
- `.github/workflows/xnu.yml` 的 “Verify reference XNU 12377.121.6 source target (fail closed)” 增加：`0002` 文件存在且包含 `fairlady_early_entry_c/fairlady_early_bootstrap_map/vc_fairlady_screen_stage/fairlady_early_screen.c`；`fairlady_early_screen.c` 包含 `FAIRLADY XNU V20`/`ULTRA-EARLY SCREEN MARKER`/`START_ENTRY`。构建后 verify 增加内核中必须出现 `FAIRLADY XNU V20`、`ULTRA-EARLY SCREEN MARKER`、`S2 ARM_INIT`、`S5 PE_IOKIT` 字节串，继续要求 `loadable/runtime_qualified/instruction_relocation_complete=true` 且 `device_runtime_tested=false`、`apple_prelinked_kexts=0`、`prelink_used=false`、kernel sha256 与资格 JSON 一致。
- 本机验证（VM，无 macOS 构建环境，未触发 Actions）：`0001+0002` 在 fresh xnu-12377 树 `git apply --check` / apply 通过；`fairlady_early_screen.c` 用 host gcc `-ffreestanding -fno-builtin -fno-stack-protector -fno-jump-tables -Wall -Wextra -Werror` 编译通过（ARM64 clang 构建须由 Actions 真实执行，不在此推断）；TOML 解析通过。**v20 尚未触发 xnu.yml、未产出 kernel.macho/payload、未实机。**

### 2.3 实机 marker 分流表（给下一次 v20 只读内存诊断用）

| 屏幕最后可见 | 静态结论/下一步 |
|---|---|
| 仍旧 UniXNU 帧，连 48×48 品红块都没有 | 未到 `_start` 或 MMU off 的首个 framebuffer store 异常/未写入；优先查 DarwinBoot 入口/MMU/参数与 `_start` 首指令 |
| 只有左上品红块，无 `FAIRLADY XNU V20` 标题 | `fairlady_early_entry` 汇编已执行，C `fairlady_early_entry_c` 在清屏/解析/画标题前失败（栈/映射/编译调用/异常）；查 `fairlady_early_stack` 地址、`-mgeneral-regs-only` 生成物 |
| 完整标题 + `S1 START_ENTRY`，无 S2 | XNU C 早期入口已运行；失败在 S1 返回到 `start_first_cpu`/`common_start`/MMU 开/KVA `arm_init` 入口之间（bootstrap 映射/栈切换/MMU 参数） |
| S2 后停在 S2 | `arm_slide_rebase_and_sign_image`/`arm_static_if_init`/`cpu_data_init`/timer config 等 `arm_init` 前段 |
| S3 后停在 S3 | `PE_init_platform(FALSE)`（DT/平台识别、`pe_identify_machine` 等） |
| S4 后停在 S4 | `arm_vm_init` 内部或切到 kernel pmap 后、`PE_create_console` 前；注意 S5 用 `vinfo` KVA，若 pmap/console 未起，S5 不出现不能区分 `arm_vm_init` 内挂死 |
| S5 后停在 S5 | 已过 `arm_vm_init`、到达 `kernel_bootstrap_thread` 的 `PE_init_iokit()` 调用前/内；查 `PE_init_printf(TRUE)`、DT `/chosen/memory-map`、`pe_prepare_images` |
| S6 后停在 S6 | 已到 `vc_fairlady_boot_logo(18)` 前一语句；查 `vc_fairlady_boot_logo` 入口 `!vinfo.v_depth` 早退/清屏 `vc_blit_rect` |
| S7 LOGO_BODY + 苹果标/进度条 | `vc_fairlady_boot_logo` 已实际在 1216×2640 GOP 缓冲上运行（仍需实机照片确认 panel scanout/背光）；不推断完整根/桌面 |
| 出现 XNU panic 文字 | 记录首行/末尾行/寄存器；若 panic 在 `PE_create_console` 前仍可能无文字，需结合最后 stage 判断 |

实机命令沿用 v20 构建产物的只读内存路径（`fastboot boot Mu-fairlady.img` → 等 `fairlady-uefi` → `fastboot stage <v20 payload>` → `fastboot oem ramdisk`），不 flash/erase/format/写 GPT/UFS；`v19` 不重复跑。

## 3. live GPT/只读采集与 board.toml 更新（Flyme 12.7 adb，已执行但受限）

- 设备 `3B164G01TZH00000`（PLZ110 / OP64DDL1）回到 Flyme `12.7.0.0A`（Android 16，slot `_a`，`ro.debuggable=0`，shell uid 2000）后，执行 `tools/read_live_gpt_readonly.py --adb C:\Android\adb.exe --serial 3B164G01TZH00000 --out v19\live-gpt-readonly.json --raw-gpt v19\live-gpt-primary-head.bin`，exit 0。
- 可读事实：`ro.product.model=PLZ110`、`ro.build.display.id=Flyme 12.7.0.0A`、`ro.boot.slot_suffix=_a`；`/dev/block/by-name/userdata -> /dev/block/sda15`，by-name 列表可读（`uefi_a->sde1`、`boot_a->sde12`、`dtbo_a->sde16`、`init_boot_a->sde31`、`recovery_a->sde28`、`super->sda14`、`userdata->sda15` 等）；`df -k /data`：1K-blocks=477,027,372，Used=271,613,828，Available=205,282,472（约 454.9 GiB total，57% used）；`ro.crypto.state=encrypted`、`ro.boot.verifiedbootstate=green`，cmdline 含 `oplusboot.verifiedbootstate=orange` 与 `msm_drm.dsi_display0=qcom,mdss_dsi_panel_AA616_P_7_A0020_dsc_cmd...:synaptics-s3910`。
- 受限项：`blockdev --getsize64 /dev/block/sda15`、`/sys/block/sda/size`、`/sys/class/block/sda15/size`、`/proc/partitions`、`/proc/device-tree/memory/reg`、`/sys/firmware/devicetree/base/memory/reg` 全部被拒；`/dev/block/sda15` 权限 `brw------- root root`；`su`/只读 `dd` 尝试均权限错误（15/47/110 bytes），`gpt_entries=0`、`userdata=null`、`raw-gpt` 未生成；JSON 生成于 Windows repo `v19/live-gpt-readonly.json`（15,974 B，`2026-12-19T12:15:55Z`），尚未同步到 VM。
- **因此没有拿到真机 LBA/UUID，不能填假值**。已把 `board.toml ["userdata"]` 的 sheng 256 GiB 占位（`first_lba=3094592/last_lba=64007162/lba_bytes=4096`）删除，改成显式：
  - `status="unresolved-live-gpt-permission-denied"`
  - `source="Flyme 12.7.0.0A adb read-only capture 2026-12-19 (uid 2000, no root)"`
  - `by_name="/dev/block/by-name/userdata -> /dev/block/sda15"`
  - `df_1k_blocks=477027372`、`df_used_1k_blocks=271613828`、`df_available_1k_blocks=205282472`、`lba_bytes=4096`
  - 不含 `first_lba/last_lba/uuid` 伪值；在取得 root/可读 GPT 路径并完成 live 校验前，禁止任何 UFS 写入/重分区/`set_active` 持久化。`tools/read_live_gpt_readonly.py` 与校验脚本未伪造数据。
- Flyme 12.7 / PLZ110 恢复包核验（Windows 本地，仅静态读取，未执行恢复）：`D:\OnePlus15T_Flyme12.7_V3-ByAcceChen_1213.zip`、`D:\OnePlus15T-Flyme12.7-V2-1204.zip` 是第三方移植 ROM（`firmware_included=false`，无 XBL/modem 等底层固件），**不是完整恢复包**；`D:\1a2b7724aaf24cc4a49f4cf0096ad6dd.zip`（ColorOS 17 / PLZ110 11.C.18 OTA 9,588,647,825 B）与 `D:\ColorOSData\10010111_25821_PLZ110_11_A_OTA_0330_all_GxJF1n_online.ozip`（约 10.55 GB）是 OTA payload，不是 EDL/firehose/完整 fastboot 回滚包；`F:\beifen\Image` 有 163 个 `.img`（约 8.22 GB，2026-10-24）与 `fastboot.bat`，无 SHA-256 清单/全分区覆盖证据；未找到 PLZ110 官方完整 EDL/firehose/fastboot 回滚包，状态未就绪。备份/回滚清单仍按 `docs/2026-12-19-ufs-dual-boot-plan.zh.md` §4–§7；未完成备份与二次确认前禁止任何内置存储写入、分区修改、格式化、`flash/erase` 或 `set_active` 持久化。

## 4. 仍未做/待确认

- v20 需提交/推送并触发 `xnu.yml`，用真实构建产出 kernel.macho/payload，并通过新 marker 内核门禁及原 11 资源/资格门禁；本地无法执行 macOS 构建，未声称 v20 构建成功。
- v20 实机只读内存诊断未运行；`device_runtime_tested` 保持 false，不推断苹果标/进度/panic 已出现。
- 真机 live GPT 的 LBA/UUID 仍缺；需要 root 或可读主 GPT 的只读路径，或用户明确批准其他只读方式；在此之前 board.toml [userdata] 保持 unresolved，不得写 UFS。
- v17/v19 的 `dram_size`/`owned_memory_size`/ADT clock 属性差异仍为静态发现，未实机验证；v20 marker 会帮助判断是否卡在 arm_init/arm_vm_init，但不替代真实内存图。
- synaptics-s3910 触控驱动移植、NativeUfs 三补丁、完整 21 GiB iOS 26.6.2 根/桌面前置条件仍按既有 `docs/2026-12-19-*` 推进，未实机不推断。
