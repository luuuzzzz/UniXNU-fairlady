# fairlady v20 超早期 XNU 屏幕 marker 与 v17/v19 静态对比

日期：2026-12-19；目标：iOS 26.6.2（23G90，iPhone18,3）/ xnu-12377.121.6（Darwin 25.6.0）/ annibale 用户态 / `source_only=true`、`apple_prelinked_kexts=0`、`prelink_used=false`。本文最初记录静态设计与构建；**2026-12-19 21:19–21:20（Windows 本地时间）已追加一次 v20 真机 RAM-only 诊断，照片确实出现 `LAST STAGE S4` / `S4 PRE_VM_INIT`（见 §2.6）**。全过程未写内置存储、未改厂商 PE32、未重跑 v19、未绕过 Actions fail-closed 门禁。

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

## 2. v20 超早期屏幕 marker 实现（已构建；已实机到 S4，见 §2.6）

### 2.1 新增/修改文件

- 新增 `xnu12377/files/osfmk/console/fairlady_early_screen.c`（freestanding，无 XNU 头依赖、无外部库调用、无 FP/SIMD（`draw_dec` 的整数 `/10` 由 AArch64 udiv 执行，不产生 libcall）；自带 5×7 字体与 16 KiB `fairlady_early_stack`）。
- 新增 `xnu12377/patches/0002-fairlady-v20-early-screen-markers.patch`，在 `0001` 之后应用，修改：
  - `osfmk/arm64/start.s`：`_start` 改 `b EXT(fairlady_early_entry)`；在 V=P/KVA bootstrap 映射完成后、`dsb ish` 前，用早期栈调用 `fairlady_early_bootstrap_map(l1_root,free_ptr,end)`（覆盖 framebuffer 范围 `0xFC300000..+0xC3F000` 的 V=P L2 表项，强制改写成 2 MiB write-combining block 模板 `pa | (1<<54) | (1<<53) | 0x605`，与 v17 `early_boot_progress_map` 一致；范围外映射不动，新 L2 页从 free_ptr 分配，上限 `bootstrap_pagetables + 32*PGBYTES`）。新增 `fairlady_early_entry`：MMU/cache off 时先直接用 `boot_args.Video.v_baseAddr`（缺省 `0xFC300000`、缺省 row 4864）在 framebuffer 左上角画 48×48 品红色块（纯汇编，保证即使 C 失败也有可见证据），再切换到 `fairlady_early_stack` 调 `fairlady_early_entry_c(x0=boot_args PA)`；返回后恢复 `x0=boot_args PA` 跳转 `start_first_cpu`。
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
- 本机静态验证（VM）：`0001+0002` 在 fresh xnu-12377 树 `git apply --check` / apply 通过；`fairlady_early_screen.c` 用 host gcc `-ffreestanding -fno-builtin -fno-stack-protector -fno-jump-tables -Wall -Wextra -Werror` 编译通过（ARM64 clang 构建由 Actions run 26 真实执行，见 §2.4）；TOML 解析通过。
- 2026-12-19 静态复查又修正四处会毁掉实机 marker 的缺陷：C 符号统一为导出的 `fairlady_early_screen_stage`（patch 引用一致）；`start_first_cpu` 调 map 前在 early stack 用 `stp x19,x30` 保存旧 SP 与 arm_init KVA/LR、返回后恢复；`fairlady_early_entry` 对 `x0==0` 或 KVA/异常 boot_args 做 guard 再回退 `xFC300000/4864`；bootstrap map 对 framebuffer 范围已有 L2 entry 强制覆写为 WC block 而不是保留 WB。修复提交 `e9f4433eba9a9318457061a8dc918f81641cea08`。

### 2.4 v20 Actions run 26 真实构建与 payload 打包结果（2026-12-19）

- 触发：commit `e9f4433eba9a9318457061a8dc918f81641cea08`，分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`，workflow `xnu.yml`；run id `50489434275`（run_number 26），URL https://github.com/luuuzzzz/UniXNU-fairlady/actions/runs/50489434275 。结论 **completed success**（2026-12-19T13:09:02Z），全部 fail-closed 门禁与 11 项资源/NativeUfs/SMMU/AMFI/panic-entry/qualify/payload 检查保留并 PASS，无失败日志、无绕过。
- artifact `fairlady-xnu-26` id `17311047069`，zip 大小 15,305,763 B，digest `sha256:787800c832b566b79c3ccfc996c17af809c6bbe43755aae9dde4f7ef0aa5bf94`；已归档 `gh-run-26/actions-run.log`（2,356,175 B）、`gh-run-26/artifact/fairlady-xnu-26.zip` 与解包 `gh-run-26/artifact/out/fairlady/`。
- 新内核 `v20/kernel.macho`：21,121,192 B，SHA-256 `69f742f76e82cd000293e21ce2cf8d1a7d25ff2370b574ddcd43c2d259475729`；thin arm64 MH_EXECUTE，cputype `0x100000c`、filetype 2、ncmds 25、UUID `c71f02b329653ecc93988915830464c4`，符号 94,803、未定义符号 0、nextrel 0、nlocrel 113,594。`v20/kernel.json`（7,718 B，sha256 `b1d6420c249ba87e66f83d9957d0062ee297f9ec6540924c9595f48d6a328ba0`）：`loadable=true`、`runtime_qualified=true`、`instruction_relocation_complete=true`、`device_runtime_tested=false`、`source_only=true`、`apple_prelinked_kexts=0`、`prelink_used=false`、`kernel_sha256` 与文件一致。
- kernel 内字节串逐项确认（offset）：`S5 PE_IOKIT`@389473、`S7 LOGO_BODY`@600871、`S2 ARM_INIT`@624090、`S3 PE_PLATFORM`@624102、`S4 PRE_VM_INIT`@624490、`FAIRLADY XNU V20`@625057、`ULTRA-EARLY SCREEN MARKER`@625074、`S1 START_ENTRY`@625131、`S6 LOGO_CALL`@1542125；另含 `Darwin Kernel Version 25.6.0`、`xnu-12377.121.6`、`fairlady AA616_P_7_A0020 1216x2640 GOP BootProgress GopFramebuffer synaptics-s3910`、NativeUfs markers。
- 原始 Actions payload `out/fairlady/payload/payload.img` 188,743,680 B sha256 `cd44485876d539091e3e864d9aab07cfa213b7cbb97754c5a3438fbb1bbc6b4b`，与 v19 相同缺 v11 所需 loader（上游 payload 契约假设 loader 在 FV）。按 v19 已验证方式在 `/tmp/pr20` 复制 `payload-root`，用 `tools/build-fairlady-payload.py --kernel v20/kernel.macho --payload-root /tmp/pr20 --size-mib 180` 重打包（未改仓库 `payload-root`）：
  - **`v20/Mu-fairlady-payload-v20.img`：188,743,680 B（180 MiB），SHA-256 `c79afbaecf3af7d5fd9829d12df465e17e92490720c18b4682c00d5729a53b35`**；manifest `v20/v20-v11compat-manifest.json`，SHA-256 `5754b2386dfdab4d924320d97e72f120c634d953c551c53deb7ad6f680bc0e3a`；`v20/run-v20.ps1` 已校验该 payload 哈希与 v11 固件哈希 `91974f65...c494`。
  - FAT 内容 5 文件：`UniXNU.efi` 95,232 B `07b71ead...5f1e28`、`unixnu.toml` 295 B `f77e4ead...b3ce`、`Payloads/DarwinBoot.efi` 25,600 B `86ae287e...b30a9`、`Payloads/kernel.macho` 21,121,192 B `69f742f7...475729`、`Payloads/kernel.macho.adt` 11,256 B SHA-256 `b2567f97ec1ddd21bce83cd788074bb9f9ccfd339a32f16468fb5c950d040516`（ADT 仅 `random-seed` 每次重生成变化；dram/owned/boot-args 语义不变；memory-map 仍无 RAMDisk/TrustCache；无 initrd/rd=md0）。`v20/payload.json`（Action 原物）sha256 `ac5262c08f9d948d034ce2751bef546f6fb7c504976b8612143b2b3786b95cd1`。
- 未改：`dram_size=0x80000000`、`owned_memory_size=0x130000000`、ADT 语义、厂商 PE32、NativeUfs 三补丁与苹果标 `vc_fairlady_boot_logo` 均保留。`v20/kernel.json` 的 `device_runtime_tested=false` 保持未手改；真机诊断结果与分流见 §2.6，不推断苹果标/进度/桌面。

### 2.5 `fairlady_early_entry` 插入位置与 MMU/TTBR0 映射状态静态核对（修复后）

1. DarwinBoot `DarwinEnter` 清 `SCTLR_EL1` 的 M/C/I（bit0/bit2/bit12）后 `br x1`；xnu `_start` 第一条指令即 `b EXT(fairlady_early_entry)`（在 `b start_first_cpu` 位置之前，`ARM64_PROLOG` 之后）。此时 MMU、D-cache、I-cache 全关；`fairlady_early_entry` 先 `msr DAIFSet`，以 `x0=boot_args PA` 读 `0x28 v_baseAddr`/`0x38 v_rowBytes`，纯汇编向物理地址 `0xFC300000` 直接 `str w` 画 48×48 品红块；MMU off 时该 store 不依赖页表/TTBR0，不会因映射未建而假阴性。
2. 随后切到 `fairlady_early_stack` 顶端（16 KiB，链接镜像物理可寻址的早期栈）调用 freestanding C `fairlady_early_entry_c(boot_args PA)`：同样在 MMU off 下清屏深蓝、写 header/右上品红 swatch/`FAIRLADY XNU V20`/`ULTRA-EARLY SCREEN MARKER`/`BA/FB/W/H/DPI/ROW` 与 `S1 START_ENTRY`，再恢复 `x0=boot_args PA` 返回 `start_first_cpu`；未经过任何 KVA 高地址或页表。
3. `start_first_cpu` 先用 `create_bootstrap_mapping` 建 V=P（x1）与 KVA（x3）两套 bootstrap 映射；在 `dsb ish` 与 `common_start` 开 MMU 之前，将 x19/x30 存到 early stack，调用 `fairlady_early_bootstrap_map(x0=V=P L1 root, x1=free_ptr, x2=end)`，再恢复 SP/LR。该函数只改 V=P L1 下覆盖 framebuffer 的 L2 entry，写入 `pa | (1<<54)|(1<<53)|0x605`（2 MiB block，write-combining 模板）；`g_fb_base`/宽/高/stride 是 `fairlady_early_entry_c` 留下的全局。`common_start` 之后 TTBR0 仍指向该 V=P 表、TTBR1 指向 KVA 表，因此 **S2/S3/S4**（`arm_init` 里、`arm_vm_init` 之前）仍通过低地址 `0xFC300000` 走 TTBR0 的 WC block 直接写屏，不会留 D-cache。
4. `arm_vm_init` 末尾执行 `set_mmu_ttb_alternate(cpu_ttep)` 与 `set_mmu_ttb(invalid_ttep)`，TTBR0 被切到 invalid_ttep，低地址 PA 不再映射；因此 **S5/S6/S7 不能再用固定 0xFC300000**。当前 0002 已把 S5 (`startup.c` `PE_init_iokit` 前)、S6 (`pe_init.c` `vc_fairlady_boot_logo` 前) 与 S7 (`video_console.c` logo 清屏后) 都改为 `vc_fairlady_screen_stage()` → `fairlady_screen_stage_kva(vinfo.v_baseaddr, vinfo.v_rowbytes, vinfo.v_width, vinfo.v_height, ...)`；`vinfo` 由 `PE_create_console()`→`PE_initialize_console()`→`initialize_screen()` 在 `arm_vm_init` 之后 `ml_io_map` 建立 KVA 并填入。S2/S3/S4 在 `arm_vm_init` 之前调用 `fairlady_early_screen_stage()` 继续用 V=P TTBR0 低地址；两条路径分别核对，避免 S5/S6 的 invalid_ttep 假阴性。
5. 静态风险保留、待实机 marker 判定：`dram_size=0x80000000` 与 `owned_memory_size=0x130000000`/`physBase=0x0C0004000` 不一致；ADT `/cpus/cpu0` 无 `bus-frequency`/`clock-frequency` 等属性（`pe_identify_machine` 的 `bus_clock_rate_hz` 可能为 0）；framebuffer claimed window 与 `arm_vm_init` 页表预留；这些都不在本次改动中，待 v20 S1–S7 分流后再决定是否修改。

### 2.6 v20 实机 RAM-only 诊断结果（2026-12-19 21:19–21:20，一次；未写 UFS）

- 执行前设备已回 Flyme 12.7.0.0A（Android 16，slot `_a`），沙漏 adb 1.0.41 可见 `3B164G01TZH00000 product:PLZ110 model:PLZ110 device:OP64DDL1`。执行 `tools/read_live_gpt_readonly.py --adb <沙漏 adb> --serial 3B164G01TZH00000 --out v20/live-gpt-readonly-20261219-2.json`（`2026-12-19T13:19:01Z`）：`gpt_error=GPT read unavailable/permission denied`、`gpt_entries=0`、`userdata=null`、`slot_suffix=_a`，`df -k /data` 行为 `/dev/block/sda15 477027372 272246564 204649736 58%`（挂载点显示 `/apex/com.android.art/bin/dex2oat64`）；仍无真实 LBA/UUID。
- `adb reboot bootloader` 后采集 `fastboot getvar all` 359 行（16,162 B，SHA-256 `7678249a9ff534f600287eefec2f64caabc4dc4ce27e3f9dbc8fb3566aa97d19`），归档 `v20/fastboot-getvar-all.txt`：`current-slot:a`、`slot-successful:a:yes`、`slot-unbootable:a:no`、`slot-retry-count:a:7`、`slot-successful:b:no`、`slot-unbootable:b:no`、`slot-retry-count:b:7`、`product:canoe`、`variant:SM8 UFS`、`unlocked:yes`、`erase-block-size:0x1000`、`logical-block-size:0x1000`、`partition-size:userdata:0x71BB90F000`、`partition-type:userdata:f2fs`、`partition-size:super:0x439000000`、`partition-size:boot_a/b:0x6000000`。`fastboot getvar` 不提供 GPT first/last LBA 或 UUID。
- `v20/fastboot_v20.log`（3,128 B，SHA-256 `dcfc33b580698d1da34b88587548d55672241d1fe59b437160e77b76e9ddf2bb`）：v11 `Mu-fairlady.img` 3,309,568 B SHA-256 `91974f659c0655c7ca259972f5e693f072703aa9784319328ea7f41abc36c494` 校验通过；`fastboot boot Mu-fairlady.img (v11)` exit=0 OKAY；30.6 s 后见 `fairlady-uefi fastboot`；`fastboot stage Mu-fairlady-payload-v20.img`（Windows 打包版 188,743,680 B SHA-256 `b4a49bc404a5bc076efe48d5f175a5c8dcb551d6c1cdd1996396a8a5474f1156`，manifest `v20/v20-v11compat-manifest-windows.json` SHA-256 `e580d6078fa1f54f539593244caacc917dcf38a175ca89673404ab75b8c85a4f`）发送 184,320 KB OKAY [5.090 s]；`fastboot oem ramdisk` OKAY [0.035 s]。随后 USB 设备消失，2.44/3.45/4.70/7.93 s 仅短暂见 `fairlady-uefi`；所有定时 `oem log`/`oem screenshot` 因设备不在场被 skipped，未保存 v20 OEM log/BMP，最终 fastboot/adb 均空。全程无 flash/erase/format/写 UFS。
- 实机照片归档 `v20/v20_photo_real_device_20261219.webp`（原图 `https://aka.doubaocdn.com/s/QmLhac3r3q`，1,854,866 B，SHA-256 `81058422901a5a64edb8edd2991e16315d5d3a696ef249129a8a6a36ccc06123`）：屏幕约上半区为深蓝清屏背景，下缘橙黄水平线；黑色 footer 清楚显示 **`LAST STAGE S4`** 与 **`S4 PRE_VM_INIT`**。约下半区仍保留 v19/UniXNU 菜单旧内容（`arm64_svc_call failed`、蓝色块、`UniXNU in 1`、底部 `Up/Down: select...`）。**未见** `FAIRLADY XNU V20` 标题、顶部黄/蓝 header 条、48×48 品红块、`ULTRA-EARLY SCREEN MARKER`、S1–S4 阶段行与 y=760 蓝线；**未见** S5/S6/S7、苹果标、进度条、XNU panic/寄存器。
- 照片几何反推（未证实原因）：按屏幕约 2640 行几何，橙线约在屏幕 47.5% 高度、实色清屏约止于 58% 高度，footer 220 行下方约 60 行清屏色，与 `g_fb_height≈1536(0x600)` 相符（`draw_footer` 的 `y=height−280=1256`，画 220 行到 1476，清屏 1536 行余 60 行，随后才是旧 UniXNU 帧）。但 v20 反汇编的 `fairlady_early_entry_c` 确实从 `boot_args+0x48` 读 height，fallback 为 2640，且没有找到把 2640 改成 1536 的静态赋值；**1536 现象仅记录为观察，未解释**，需真实 boot_args/S1 证据。
- v20 `kernel.macho` 入口/符号静态反汇编核对：LC_UNIXTHREAD 的 PC=`0xFFFFFFF00755f4a8`，对应符号 `__start`，首条指令 `b 0xFFFFFFF007562520`（`fairlady_early_entry`；符号表中 `_start` 位于 `0xFFFFFFF0075f1c08` 是另一函数）；`fairlady_early_entry_c=0xFFFFFFF007554448`、`fairlady_early_screen_stage=0xFFFFFFF007553910`、`fairlady_screen_stage_kva=0xFFFFFFF0075543e4`、`fairlady_early_bootstrap_map=0xFFFFFFF007555cf4`、`fairlady_early_stack=0xFFFFFFF007e3c6e0`、`bootstrap_pagetables=0xFFFFFFF0071eb000`、`font5x7=0xFFFFFFF00700d554`；BSS globals `g_fb_base=0xFFFFFFF008037d88`、width `…d90`、height `…d94`、rowbytes `…d98`、stride_px `…d9c`、ready `…da0`、stage_lines `…da4`，与 bootstrap 表/栈不重叠。`fairlady_early_entry_c` 反汇编按 `x0+0x28/0x38/0x40/0x48/0x50` 读 Video 并含 1216/4864/2640 fallback；`fairlady_early_screen_stage` 从 `g_fb_height` 取高度，footer `y=(height>0x118)?height−0x118:0`（0x118=280），阶段行 `y=430+62*g_stage_lines`。
- **S4 位置与分流结论**：S4 在 `osfmk/arm/arm_init.c` 读取 `/chosen/dram-base`、`/chosen/dram-size`，设置 `gDramBase/gDramSize/pmap_first_pnum=atop(gDramBase)` 之后、紧邻 `arm_vm_init(xmaxmem,args)` 调用（行 602）之前。本次照片证明 v20 已实际通过 `_start`→`fairlady_early_entry`→S1→S2→S3→`PE_init_platform`→S4，停在 `arm_vm_init` 调用前/内部；**未到 S5 `PE_init_iokit`**。因 v20 未链接 BootProgress 且 `serial=0`，`arm_vm_init`/`PE_create_console` 前没有屏幕 kprintf，静默 panic/断言/异常/死循环均不能由照片排除。`device_runtime_tested=false`（kernel.json 未手改），无苹果标/桌面证据；设备运行后 USB 消失，需物理重启回 Flyme/fastboot 才能继续，且不重复跑 v19。
- 保留的静态候选风险（均未由更细 marker 实机证实）：`dram_size=0x80000000` 与 `owned_memory_size=0x130000000`/`physBase=0x0C0004000`/`memSize=0x130000000`（窗口终点 `0x1F0004000`）不一致；ADT `/cpus/cpu0` 缺 `bus-frequency`/`clock-frequency` 等属性；framebuffer `0xFC300000..0xFCF3F000` claimed window / `is_dram_addr` 边界。xnu-10063 上游有 `native-4k-user-abi.patch`/`native-4k-dynamic-memory-l3.patch`/`native-4k-bootstrap-capacity.patch`，xnu12377+annibale overlay 未应用；但 annibale K90 loader 自身也写非零 `dram-base/dram-size=phys_base/win_size` 且默认窗口约 6 GB，所以“缺 native-4k 补丁”只是一个静态候选，不能断言为 S4 根因。

### 2.3 实机 marker 分流表（v20 已按此表分流到 S4）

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

- v20 Actions run 26 已真实构建成功，v20 payload 已按 v11 兼容重打包，并完成一次 RAM-only 实机诊断到 S4（§2.6）；未到 S5/S6/S7、无苹果标、无桌面/挂根证据。
- 待定位：S4 后停在 `arm_vm_init` 前/内部的具体挂点；需在不写 UFS 前提下设计下一版更细 marker/诊断（并解释照片几何反推的 `g_fb_height≈1536` 与静态 `boot_args.v_height=2640` 不一致），未获用户确认前不新增/重跑实机镜像，不重复跑 v19。
- 真机 live GPT 的 LBA/UUID 仍缺；两次只读采集均被 uid 2000 权限拒绝（`gpt_entries=0`），`fastboot getvar all` 只提供分区大小/类型/slot；需要 root 或可读主 GPT 的只读路径，或用户明确批准其他只读方式；在此之前 `board.toml [userdata]` 保持 unresolved，不得写 UFS。
- `dram_size`/`owned_memory_size`/ADT clock 属性差异仍为静态候选风险，未由更细 marker 证实；`fastboot getvar all` 只读补充不替代真实 GPT/内存图。
- synaptics-s3910 触控驱动移植、NativeUfs 三补丁、完整 21 GiB iOS 26.6.2 根/桌面前置条件仍按既有 `docs/2026-12-19-*` 推进，未实机不推断。

### 3.1 只读补充分区镜像大小（Flyme ROM manifest 与 PLZ110 ColorOS OTA payload manifest）

本次在 Windows 上仅用 zipfile/只读 protobuf 解析（不提取镜像、不连接设备、不写盘），完整 67/69 分区清单与 SHA-256 已保存 `resources/fairlady-plz110-ota-manifests-20261219.json`（25,554 B，SHA-256 `507a2d004c163cc6979fa0e4c9ba896dc86fed8e16a43cbfe534bf1cb3fea0a5`；复现脚本 `tools/read_plz110_ota_manifests_readonly.py`）。这些是 **payload 内 new_partition_info 的镜像字节大小**，不是 block 设备物理分区容量，也不含 GPT LBA/UUID/userdata 物理几何；只能作为备份/回滚清单的最小镜像尺寸依据。

| 分区 | ColorOS 17 `PLZ110_17.0.1.200(CN01)`（67 分区） | ColorOS 16 `PLZ110_16.0.9.400(CN01)`（69 分区） |
|---|---:|---:|
| system | 1,048,903,680 | 991,662,080 |
| system_ext | 934,305,792 | 862,744,576 |
| product | 168,960,000 | 9,207,808 |
| vendor | 463,626,240 | 467,705,856 |
| odm | 3,113,709,568 | 2,978,332,672 |
| boot | 100,663,296 | 100,663,296 |
| init_boot | 8,388,608 | 8,388,608 |
| vendor_boot | 100,663,296 | 100,663,296 |
| recovery | 104,857,600 | 104,857,600 |
| dtbo | 25,165,824 | 25,165,824 |
| vbmeta | 8,192 | 12,288 |
| vbmeta_system / vbmeta_vendor | 4,096 / 4,096 | 4,096 / 4,096 |
| xbl / xbl_config | 1,183,744 / 409,600 | 1,183,744 / 393,216 |
| uefi | 2,797,568 | 2,797,568 |
| modem | 367,001,600 | 367,001,600 |
| system_dlkm / vendor_dlkm | 14,503,936 / 52,613,120 | 14,221,312 / 146,305,024 |
| my_product / my_stock | 1,298,513,920 / 4,765,442,048 | 1,432,023,040 / 4,454,256,640 |
| my_region / my_manifest | 7,258,112 / 667,648 | 7,053,312 / 700,416 |
| vm-bootsys / qtvm_dtbo | 284,999,680 / 5,242,880 | 284,999,680 / 5,242,880 |

- ColorOS 17 OTA zip `D:\1a2b7724aaf24cc4a49f4cf0096ad6dd.zip` 9,588,647,825 B（`FILE_SIZE=9588641649`，`METADATA_SIZE=351171`，`ota_target_version=PLZ110_11.C.18_1180_202611040742`，post-build `CP2A.260605.016/B.538ec70-...`）；ColorOS 16 ozip `D:\ColorOSData\10010111_25821_PLZ110_11_A_OTA_0330_all_GxJF1n_online.ozip` 11,331,157,142 B（`FILE_SIZE=11331149774`，`METADATA_SIZE=397263`，`ota_target_version=PLZ110_11.A.33_0330_202606250758`，`wipe=1`/`ota-downgrade=yes`/`POWERWASH=1`）。
- Flyme ROM manifest（此前只读解析）：`OnePlus15T_Flyme12.7_V3-ByAcceChen_1213.zip` 11,647,148,085 B（`ROM036a`，`firmware_included=false`，逻辑镜像 system 5,377,110,016 / system_ext 709,824,512 / product 1,870,835,712 / vendor 506,511,360 / odm 3,136,290,816，非逻辑/引导 vendor_boot 27,557,888 / init_boot 8,388,608 / vbmeta 65,536）；`OnePlus15T-Flyme12.7-V2-1204.zip` 11,640,911,437 B（`ROM035`，`firmware_included=false`，保留 base firmware 的 boot 100,663,296 / dtbo 25,165,824 / system_dlkm 14,503,936 / vendor_dlkm 52,613,120 等引用）。两者均不含 XBL/modem 等底层固件，**不是完整恢复包**；PLZ110 官方完整 EDL/firehose/fastboot 回滚包仍未就绪。
- 设备随后已重新枚举并完成第二次 live GPT 只读采集与 `fastboot getvar all`（见 §2.6）；live GPT 仍被权限拒绝（`gpt_entries=0`），`getvar` 只得到分区大小/类型/slot，不提供 LBA/UUID。`board.toml [userdata]` 继续 `status="unresolved-live-gpt-permission-denied"`，不伪造 LBA/UUID；仍禁止任何 UFS 写入/重分区/`set_active` 持久化。
