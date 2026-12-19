# fairlady v21 早期 VM 静态审计与 S4 细化 marker 设计（2026-12-19）

范围：OnePlus 15T / fairlady（PLZ110）、xnu-12377.121.6（Darwin 25.6.0）、annibale kernel `8ef044f2` / userland `9d1d5bcc`、`source_only=true`、`apple_prelinked_kexts=0`。本轮只做静态核对、CI 构建与 RAM-only 诊断补丁设计；不改厂商 PE32、不写 UFS/GPT、不重分区、不 flash/erase、不持久化 `set_active`；未实机验证前不推断苹果标、桌面或挂根；不重复跑 v19。

## 1. v20 实机基线（只读证据，不作根因推断）

- v20 实机 RAM-only 一次：v11 `Mu-fairlady.img` → `fairlady-uefi` → stage Windows v20 payload → `oem ramdisk`，无 flash/erase/UFS 写。照片 `v20/v20_photo_real_device_20261219.webp`（sha256 `81058422…06123`）显示：
  - 约上半屏深蓝清屏（`0xFF101820`）、下缘橙黄水平线，黑色 footer `LAST STAGE S4` / `S4 PRE_VM_INIT`；
  - 约下半屏保留旧 UniXNU 菜单残帧；
  - 未见 `FAIRLADY XNU V20` 标题、顶部黄/蓝条、48×48 品红块、`ULTRA-EARLY SCREEN MARKER`、BA/FB/W/H/DPI/ROW 行、y=760 蓝线、S1–S3 行文本、S5–S7、苹果标、XNU panic/寄存器。
- v20 停在 S4 只说明最后可见 marker 是 `S4 PRE_VM_INIT`（`arm_init.c` 设置 `gDramBase/gDramSize/pmap_first_pnum` 之后、`arm_vm_init(xmaxmem,args)` 调用之前）；没有屏幕 panic 不等于没有 panic/断言：v20 未链接 BootProgress、`serial=0`，且 `PE_create_console` 之前的 console 尚未初始化。
- 照片几何反推有效 `g_fb_height ≈ 1536 (0x600)`，与 DarwinBoot 期望 boot_args `v_height=2640 (0xA50)` 不一致；目前仅作未解释观察。设备运行后 USB 消失，尚未物理重启回 Flyme 12.7 / fastboot；未连接 adb/fastboot，本轮不做任何实机推断。

## 2. boot_args / Video 布局与 DarwinBoot 写入核对

### 2.1 ABI 偏移

XNU `pexpert/pexpert/arm64/boot.h`（`struct boot_args` / `struct Boot_Video`）与 DarwinBoot `BootArgs.h`（`DARWIN_BOOT_ARGS`）静态核对一致：

| boot_args 偏移 | 字段 | 说明 |
| --- | --- | --- |
| 0x00 | Revision/Version/Padding | u16/u16/u32；XNU 编译器隐式 padding |
| 0x08 | virtBase | DarwinBoot 写 `Kernel.Base` |
| 0x10 | physBase | DarwinBoot 写 `Address`（实际窗口起始 PA） |
| 0x18 | memSize | DarwinBoot 写 `WindowSize` |
| 0x20 | topOfKernelData | `Address + Used` |
| 0x28 | `Video[0] v_baseAddr` | GOP `FrameBufferBase` |
| 0x30 | `Video[1] v_display` | 1 |
| 0x38 | `Video[2] v_rowBytes` | `PixelsPerScanLine * 4` |
| 0x40 | `Video[3] v_width` | `HorizontalResolution` |
| 0x48 | `Video[4] v_height` | `VerticalResolution` |
| 0x50 | `Video[5] v_depth` | 32 |
| 0x60 | deviceTreeP | `Kernel.Base + TreeAddress - Address` |
| 0x6c | CommandLine[1024] | 内核 args |
| 0x478 | memSizeActual | `WindowSize` |
| 0x480 | sizeof(boot_args) | `STATIC_ASSERT` 一致 |

因此 v20 `fairlady_early_entry_c` 读取 `[x0+0x28]` fb、`[x0+0x38]` rowBytes、`[x0+0x40]` width、`[x0+0x48]` height、`[x0+0x50]` depth 与期望布局一致；高度 2640 会通过其 `320..8192` 合法性检查并被保留（不会因 sanitize 变成 1536）。
DarwinBoot `DarwinBootVideoFromGop` 校验 GOP 像素格式 `PixelBlueGreenRedReserved8BitPerColor`、分辨率非零、`PixelsPerScanLine >= width`、`FrameBufferSize >= rowBytes*height`；v19 屏幕日志记录 `video base=0xFC300000 display=1 row=4864 width=1216 height=2640 depth=32`，`inputs validated`，说明 DarwinBoot 当时从 GOP 取到 1216×2640/4864/32 并写入 `DARWIN_BOOT_ARGS.Video`。
v20 `fairlady_early_entry` 在 `x0` 非物理 boot_args 指针（0 或 KVA/异常值）时才会跳过 Video 并回退 1216×2640/4864；若读到合法 boot_args 但 +0x48 为 0x600，则 1536 会通过合法性检查直接成为 `g_fb_height`。1536 究竟来自 DarwinBoot 写入的 args、入口寄存器/args 地址不对，还是进入 XNU 后内存被改写，v20 照片无法区分；v21 新增 footer 第三行 `BAH=<raw boot_args height> H=<effective height> W=<width> R=<rowBytes>`，以及 S4.5 之后的 `phystokv` alias marker，用于实机读出实际 raw/effective 值。

### 2.2 DarwinBoot 内存窗口与 ADT `/chosen` 写入

DarwinBoot 从 ADT `/device-tree/chosen` 解析 `darwinboot-memory-size` 为 `WindowSize`（`DarwinWindowSizeValid` 检查），随后 `AllocateWindow(Kernel, WindowSize, &Address)` 在 UEFI conventional memory 中分配窗口并对齐；v20 由 `ArgsAddress=0x0C29EC000`、`Kernel.End-Kernel.Base=0x29E8000` 可反推 `Address=0x0C0004000`、`WindowSize=0x130000000`，`TreeAddress=0x0C29ED000`。DarwinBoot 写入 `Args->PhysicalBase=Address`、`MemorySize=WindowSize`、`MemorySizeActual=WindowSize`、`TopOfKernelData=Address+Used`、`VirtualBase=Kernel.Base`、`Video` 拷贝。
关键静态发现：DarwinBoot 只有在 ADT `/chosen/dram-base`（或 `dram-size`）为 **0** 时才执行 `WriteUnaligned64` 将运行期 `Address`/`WindowSize` 回写到 ADT（`// Zero placeholders request the XNU-visible RAM range actually owned by this boot`）；当前 `board.toml [payload] dram_size="0x80000000"`、`[payload.adt] owned_memory_size="0x130000000"`、`scripts/make-fairlady-adt.py` 默认 `dram-base=0x80000000`/`dram-size=0x80000000`，生成出的 ADT `/chosen` 中二者非零陈旧占位值。因此 DarwinBoot 不会更新它们，XNU `arm_init` 从 `/chosen` 读到的是 `gDramBase=0x80000000`、`gDramSize=0x80000000`，而 `arm_vm_init` 使用 `boot_args->physBase=0x0C0004000`、`memSize=0x130000000`（[0x0C0004000, 0x1F0004000)）。这是强候选根因，但 v21 未实机前不把它宣称为已证实根因；v21 payload 也不改 ADT/dram 参数，以免改变诊断变量。

## 3. `arm_vm_init(xmaxmem,args)` 前置条件与内存图审查

- `arm_init`（`osfmk/arm/arm_init.c`）在 S4 前设置：`gDramBase/gDramSize` 取 `/chosen` 的 `dram-base/dram-size`（当前 0x80000000/0x80000000），`pmap_first_pnum=atop(gDramBase)`（16 KiB 软件页下为 0x20000）；`xmaxmem` 来自 `PE_get_default("hw.memsize")`，当前 ADT `defaults` 仅 `vmm-present=1`、`sleep-disabled=1` 等，**没有 `hw.memsize`**，`xmaxmem` 走缺省失败路径为 0（不触发 `mem_size > memory_size` 钳制）。`boot_args->memSize=0x130000000`，`arm_vm_init` 内 `gPhysBase=0x0C0004000`、`gPhysSize=mem_size=0x130000000`、`real_avail_end=0x1F0004000`、`avail_end=0x1F0004000`；`physmap_base=phystokv(topOfKernelData)+slide`（slide 来自 `early_random()`），`topOfKernelData=Address+Used`。
- `dynamic_memory_begin` 由静态内核映射末尾加 pmap/PPL/IOFilter stacks 等计算；DEBUG 的 `BOOTSTRAP_TABLE_SIZE` 检查与 `mem_size >= (VM_MAX_KERNEL_ADDRESS-VM_MIN_KERNEL_ADDRESS)/2` 检查静态估算不会因 4.75 GiB 触发，但必须以 marker 实机确认。`arm_vm_init` 先 `init_ptpages` 建 CPU 页表（`cpu_tte`、`invalid_tte` 从 `avail_start=args->topOfKernelData` 通过 `alloc_ptpage` 分配），再 `init_ptpages(cpu_tte, dynamic_memory_begin, VM_MAX_KERNEL_ADDRESS, TRUE, ...)`，随后 `arm_vm_physmap_init(args)`、`set_mmu_ttb_alternate(cpu_ttep & TTBR_BADDR_MASK)`（TTBR1）、`ml_enable_monitor()`、`set_mmu_ttb(invalid_ttep & TTBR_BADDR_MASK)`（TTBR0 清空）、`flush_mmu_tlb()`、`kva_active=TRUE`、`cpu_tte=(tt_entry_t*)phystokv(cpu_ttep)`、`invalid_tte=(tt_entry_t*)phystokv(invalid_ttep)`，之后才 `pmap_bootstrap(dynamic_memory_begin)`、`disable_preemption()`、动态 L3 页表循环（`va_l1_end` 使用 `args->Video.v_height * args->Video.v_rowBytes`）、KTRR/CTRR 分支（本配置未定义）、`avail_start` 对齐、`patch_low_glo_static_region`、`enable_preemption`。
- ADT `/memory` 节点：`scripts/make-fairlady-adt.py` 生成的树没有 `/memory` 节点，`/memory/reg` 仍待真机核对（Android 侧读数一直被 SELinux 拒绝，无 su；此前两次只读采集均未取得）；ADT 仅通过 `/chosen` 传 dram-base/size 与 darwinboot-memory-size。`dram_size=0x80000000` 与 `owned_memory_size=0x130000000` 是 sheng 占位值，与真机 `/proc/meminfo` `MemTotal=15,436,976 kB`（约 14.72 GiB，间接观测）及真实内存窗口未核对；在未取得真机 `/memory/reg`/完整回滚备份和用户二次确认前不得把任何占位值改当真机值，也不得写入 UFS/GPT。v21 保持这些占位值不变，仅增加 marker 观测。
- `/cpus/cpu0`：ADT 只有 `state=running`、`reg=0`、`device_type=cpu`、`compatible=arm,armv8`、`timebase-frequency=19200000`，**缺少 `clock-frequency`、`bus-frequency`、`memory-frequency`、`peripheral-frequency`、`fixed-frequency`**。静态核对 `pexpert/arm/pe_identify_machine.c`：缺失这些属性不会立即 panic（默认 `timebase=24MHz`、`bus_clock=100MHz`、`cpu_clock=400MHz`），但在遍历 cpu0 时 `timebase-frequency` 覆盖为 19200000，`bus_frequency_hz` 初始为 0，最终 `bus_clock_rate_hz=0`、`bus_to_dec_rate_den=0`，为后续时钟换算留下除零/异常风险；这属于待 v21 实机 marker 之后的独立修复项，不作为 S4 首要 panic 结论。

## 4. MMU 切换后 framebuffer 0xFC300000 的映射状态与 S5 判定

- Bootstrap 阶段（v20 `start.s`）：`_start` 调 `fairlady_early_entry`，在 MMU/D-cache 关闭时直接写 PA `0xFC300000` 的 48×48 品红块并调 `fairlady_early_entry_c` 清屏/画 header/S1；随后 `start_first_cpu` 建立 V=P（TTBR0）与 KVA（TTBR1）bootstrap 表，并在打开 MMU 前调 `fairlady_early_bootstrap_map` 把覆盖 framebuffer 范围的 V=P L2 entries 写成 `pa | (1<<54)|(1<<53)|0x605`（AttrIndx=1，对应 `CACHE_ATTRINDX_WRITECOMB` 的 Normal Non-Cacheable 语义），其余 RAM 不动。因此 S2/S3/S4 通过 TTBR0 低地址写屏可见；这也解释了 v20 照片中 S4 footer 可见。
- `arm_vm_init` 内 `arm_vm_physmap_init(args)` 用 `ptov_table` 建立新的 KVA physmap：低端内核段 `arm_vm_physmap_slide(... AP_RWNA ...)`，`end_kern..phystokv(topOfKernelData)` 用 `arm_vm_page_granular_RWNX`，其余 `topOfKernelData..real_avail_end` 用 `arm_vm_physmap_slide(... AP_RWNA ...)`；这些是 **Normal Write-Back、AP_RWNA 的普通内存映射，不是 `VM_WIMG_WCOMB` 设备映射**。随后 `set_mmu_ttb_alternate(cpu_ttep)` 只换 TTBR1，`set_mmu_ttb(invalid_ttep)` 把 TTBR0 换成清零的无效表并 `flush_mmu_tlb()`；切换后低 VA `0xFC300000` 不再映射，若继续按低地址写会 data abort（会产生「未到 S5」假阴性）。
- 由于 boot_args `memSize=0x130000000` 声称窗口覆盖到 0x1F0004000，framebuffer PA 0xFC300000 落在 [0x0C0004000, 0x1F0004000) 内（偏移 0x3C2FC000），所以 `phystokv(0xFC300000)` 在 `real_phys_size` 范围内，能经 `ptov_table` 返回 KVA alias；但这是把它当普通可缓存 RAM 的映射，不是正确的设备内存映射；通过该 alias 写屏后必须用 `dc cvac` 按 64B 缓存行 clean 到 PoC 再 `dsb`，否则写可能停留在 D-cache 导致屏上假阴性。v21 的 S4.5–S4.9 正是在切换后用 `phystokv(fairlady_early_fb_pa())` alias 画 marker 并 clean cache；S5+ 的 `vc_fairlady_screen_stage` 仍走 `vinfo.v_baseaddr`（`PE_create_console`→`initialize_screen`→`ml_io_map_unmappable(...VM_WIMG_WCOMB)`，BCM2837 配置走 WCOMB）。若 vinfo 尚无效，v21 `fairlady_screen_stage_kva` 不再回退未映射低 PA，而改用已保存的 alias 并 clean cache。
- 区分「未执行到 S5」与「执行到 S5 但写屏失败」：v21 在 `arm_vm_init` 入口/参数检查/页表初始化/physmap/切换/`pmap_bootstrap` 前后/动态 L3/返回和 `arm_init` 返回后分别打 S4.1–S4.10（见 §5）。若屏上最后为 S4.1–S4.9 之一，说明还没完成 `arm_vm_init`，需按具体阶段定位入口/MMU/参数/页表问题；若 S4.10 出现而 S5 不出现，说明已从 `arm_vm_init` 返回但尚未到 `startup.c` 的 S5 或中途异常（BootProgress 仍缺，console 未初始化，需后续加更晚 marker/panic hook）；若 S4.10 与 S5 都出现（即便只经 alias fallback），说明原 v20 的 S5 失败可能只是 vinfo/GOP 映射或 cache 问题而非未执行。

## 5. v20 `screen_stage` 绘制顺序/坐标与 S1–S3 不可见的静态解释

- v20 `fairlady_early_entry_c` 顺序：`clear_screen(0xFF101820)`（若 64-bit 对齐路径按 `rowbytes*height` 清整屏）→ 黄条 `(0,0,w,18)` → 蓝条 `(0,30,w,8)` → 品红块 `(w-88,64,48,48)` → 标题 `(40,64) scale6` → `ULTRA-EARLY SCREEN MARKER` `(40,196) scale4` → BA/FB/W/H `(40,300) scale3` → DPI/ROW `(40,360)` → y=760..767 蓝线 `(40..w-40)` → `fairlady_early_screen_stage(1,"S1 START_ENTRY")`；S1–S4 每个 stage 在 `line_y=430+62*g_stage_lines` 画色条+label，再调用 `draw_footer`：`y=(height>280)?height-280:0`，黑底 220 行、顶部 8 行 stage color、第一行 `LAST STAGE Sx`、第二行 label、色条/文本。v20 反汇编静态检查显示 header 代码完整、控制流无跳过、fill_rect/draw_text 均有效；`g_fb_height=1536` 时 footer y=1256、画到 1476、余 60 行清屏色，与照片深蓝→橙线→黑 footer→旧帧位置吻合。
- S2/S3 各自 `screen_stage` 都会在同一 footer 位置重画并覆盖前一 stage，故最终只显示最后执行的 S4 footer 是设计行为；但按现有代码 S1 的 header/品红块/y760 蓝线以及 S1–S3 stage 行在 S4 前不应消失（尤其 header 在 y<400，不受 footer 覆盖）。v20 照片无可解释这些内容缺失的代码路径；可能原因包括：入口实际读取/保存了不同 height/width、早期 framebuffer 写入被后续覆盖/未落到 scanout、D-cache/MMIO 属性、或 GOP 扫描路径异常等，均为待证猜想，不写成根因。v21 的持久 trace 色块（每个执行过的 stage 向 footer 右侧追加一块 44×44 色块，最多 24 个、6 列×3 行）可在 header/行文本仍不可见时从 S4/S4.10 footer 反推 S1–S4 是否都执行；第三行 `BAH/H/W/R` 同时显示 raw boot_args 与有效值。

## 6. v21 代码与 marker 方案（RAM-only 诊断）

### 6.1 阶段与颜色（String 断言保留）

保留 v20 全部 marker 字符串作为 CI fail-closed 断言：`FAIRLADY XNU V20`、`ULTRA-EARLY SCREEN MARKER`（以 `__attribute__((used))` 兼容常量保留）、`S1 START_ENTRY`、`S2 ARM_INIT`、`S3 PE_PLATFORM`、`S4 PRE_VM_INIT`、`S5 PE_IOKIT`、`S6 LOGO_CALL`、`S7 LOGO_BODY`；新增 v21 字符串：`FAIRLADY XNU V21`（屏幕标题）、`ULTRA-EARLY VM MARKER`（used 常量）、`S4.1 VM_INIT_ENTRY`、`S4.2 ARGS_OK`、`S4.3 PT_INIT_OK`、`S4.4 PHYSMAP_OK`、`S4.5 MMU_SWITCHED`、`S4.6 PRE_PMAP_BOOT`、`S4.7 PMAP_BOOT_DONE`、`S4.8 DYN_L3_DONE`、`S4.9 VM_INIT_DONE`、`S4.10 ARM_VM_RET`。阶段码 41..49/410，颜色：红/橙/黄/绿/青/天蓝/品红/白/浅绿/亮紫。

### 6.2 插入点与函数/RVA（构建后用反汇编/符号核对）

- `osfmk/arm64/arm_vm_init.c`：
  - 入口、`gVirtBase/gPhysBase` 读取前：`S4.1 VM_INIT_ENTRY`（pre-switch，低 PA）
  - `mem_size` 计算与 unsupported memory 检查后：`S4.2 ARGS_OK`（pre-switch）
  - `init_ptpages(cpu_tte, dynamic_memory_begin, VM_MAX_KERNEL_ADDRESS, TRUE, ...)` 后、`arm_vm_physmap_init` 前：`S4.3 PT_INIT_OK`（pre-switch）
  - `arm_vm_physmap_init(args)` 后：计算 `fairlady_fb_kva = (uint64_t)phystokv((pmap_paddr_t)fairlady_early_fb_pa())`，调 `fairlady_early_set_vm_alias(fairlady_fb_kva)`，再画 `S4.4 PHYSMAP_OK`（pre-switch 低 PA）
  - `set_mmu_ttb_alternate(cpu_ttep)`、`ml_enable_monitor()`、`set_mmu_ttb(invalid_ttep)`、`flush_mmu_tlb()`、`kva_active=TRUE` 及 `cpu_tte/invalid_tte` 重新取 `phystokv` 后：`S4.5 MMU_SWITCHED`（post-switch，alias，dc cvac）
  - `pmap_bootstrap(dynamic_memory_begin)` 前：`S4.6 PRE_PMAP_BOOT`；之后：`S4.7 PMAP_BOOT_DONE`（post-switch）
  - 动态 L3 页表循环结束后：`S4.8 DYN_L3_DONE`（post-switch）
  - 末尾 `patch_low_glo_static_region` 后、`enable_preemption` 前：`S4.9 VM_INIT_DONE`（post-switch）
  - `osfmk/arm/arm_init.c`：`arm_vm_init(xmaxmem,args)` 返回后立即 `fairlady_early_screen_stage_alias(410,"S4.10 ARM_VM_RET")`（依赖已保存 alias，替代低 PA）。
- `xnu12377/files/osfmk/console/fairlady_early_screen.c`（v21 主体）：
  - 新增 `g_draw_base`、`g_fb_alias`、`g_vm_phase`、`g_trace_colors[24]/g_trace_count`、`g_ba_raw_width/height/rowbytes`；绘图原语 `clear_screen/fill_rect/draw_char/rule` 改用 `g_draw_base`。
  - `screen_stage` 每次调用登记 trace 颜色，画 stage 行（既有行为）和 footer；footer 220 行保持，第一行显示 `LAST STAGE S4.x`（`stage>=400`→`S4.`+stage-400；`>=40`→`S4.`+stage-40；否则 S+stage），第二行 label，第三行 `BAH=<raw height> H=<effective height> W=<width> R=<rowBytes>`；footer 右侧画持久 trace 色块（44×44，最多 24 个，6 列 3 行）。post-switch 画完调用 `flush_fb_cache()`（对 `g_draw_base .. +rowbytes*height` 按 64B `dc cvac` + `dsb sy`）。
  - `fairlady_early_screen_stage(stage,label)`：pre-switch，`g_draw_base=g_fb_base; g_vm_phase=0`。
  - `fairlady_early_screen_stage_vm(stage,label,fb_kva)`：post-switch，要求 canonical high KVA（`>=0xFFFF000000000000`），设置 `g_draw_base=g_fb_alias; g_vm_phase=1`；若不满足直接返回（明确留下「S4.4 有而 S4.5 无」信号）。
  - `fairlady_early_screen_stage_alias(stage,label)`：使用已保存 alias。
  - `fairlady_early_fb_pa()`：返回 `g_fb_base`（PA）。
  - `fairlady_screen_stage_kva`：若 `vinfo` base 无效（0/过小/rowbytes不足）不退回未映射低 PA，改用已保存 alias 并 flush；若有效则沿用 vinfo KVA（WCOMB，无需 alias clean），同时把 `g_draw_base=base, g_vm_phase=0`。
  - `fairlady_early_entry_c`：清零 trace 与 raw 字段；保存原始 `BA VIDEO` width/height/rowBytes 到 `g_ba_raw_*`；设置 `g_draw_base=fb`；标题改绘 `FAIRLADY XNU V21`；保留 `ULTRA-EARLY SCREEN MARKER` 副标题与 v20/v21 used marker 常量。
- 构建接线：新增 `xnu12377/patches/0003-fairlady-v21-early-vm-markers.patch`（只改 `osfmk/arm64/arm_vm_init.c`、`osfmk/arm/arm_init.c`），`tools/build-fairlady-xnu12377.sh` 在 fresh tree apply 0001→0002→0003；`tools/qualify-fairlady-xnu12377.py` runtime_checks 新增 `fairlady_v21_early_vm_markers` 并对缺失给予 `v21_missing_markers`；`.github/workflows/xnu.yml` 在 source lock 阶段校验 0003 与 early_c v21 字符串，在内核 verify 阶段断言 v21 markers 全部存在于 `kernel.macho`；全部既有 fail-closed 门禁保持，失败日志原样归档不绕过，`device_runtime_tested` 保持 false。

## 7. v21 实机分流（设计；尚未实机，不推断）

在用户确认、设备回 Flyme/fastboot 并连接后，仍按 v11 `Mu-fairlady.img` `fastboot boot` → 等 `fairlady-uefi fastboot` → stage v21 payload → `oem ramdisk`，仅 RAM-only、无 flash/erase/UFS 写入；录屏/拍照并记录最后可见 stage/RVA（RVA 由构建后 `kernel.macho` 符号 `fairlady_early_screen_stage_vm`/`fairlady_early_fb_pa`/`arm_vm_init` 等与 `VM base` 计算，见 §8/构建记录）：

- 仅 S4 无 S4.1：未进入 `arm_vm_init` 入口或跳转前异常（含入口参数/`xmaxmem` 调用约定问题）。
- S4.1 有、S4.2 无：在 `gVirtBase/gPhysBase/memSize` 计算或 unsupported memory panic 附近（panic 无屏输出，需结合 serial/后续 BootProgress）。
- S4.2 有、S4.3 无：在 `init_ptpages`/bootstrap 页表初始化/`dynamic_memory_begin` 计算/`alloc_ptpage` 阶段（含 `BOOTSTRAP_TABLE_SIZE` 检查、`bootstrap_pagetables` 容量或 `arm_vm_physmap_slide` 前）。
- S4.3 有、S4.4 无：在 `init_ptpages` 后 `arm_vm_physmap_init` 或 `phystokv(fb)` 附近（需核对 `ptov_table`/`physmap_slide`/`early_random`、`fairlady_fb_pa` 是否被覆盖）。
- S4.4 有、S4.5 无：TTBR0/TTBR1 切换后首次经 alias 写屏失败（先排除 alias 返回非 canonical/`dc cvac` 指令异常/alias 映射不可写；或 `cpu_tte/invalid_tte` 的 `phystokv` panic）。
- S4.5 有、S4.6/S4.7 无：`pmap_bootstrap(dynamic_memory_begin)` 内部（可用后续 BootProgress/更细 marker 再定位；重点核对 `gDramBase=0x80000000`/`gDramSize=0x80000000`/`pmap_first_pnum=0x20000` 与 `gPhysBase=0x0C0004000`/`memSize=0x130000000` 不一致、`dynamic_memory_begin`、avail range）。
- S4.7 有、S4.8 无：动态 L3 页表分配循环（`alloc_ptpage(FALSE)` 从错误的 `avail_start`/窗口分配、`va_l1_end` 与 Video height 计算、`pmap_init_pte_page`）。
- S4.8 有、S4.9/S4.10 无：循环后 KTRR/CPUWINDOWS 分支（本配置应未定义）、`avail_start` 对齐、`patch_low_glo_static_region` 或 `enable_preemption` 前后异常。
- S4.10 出现而 S5/S6/S7 不出现：`arm_vm_init` 已返回，异常发生在 `arm_init` 返回后到 `startup.c`/`PE_init_iokit` 之前（后续 `serial=0`、console/BootProgress 初始化、`PE_init_platform(TRUE)`、`PE_create_console` 等）；若 S5 出现但 S6/S7 不出现，重点核对 `vc_fairlady_screen_stage`/`vinfo` 映射与 `PE_init_iokit`、`vc_fairlady_boot_logo`。
- 若 S1–S4 trace 色块在 S4 footer 右侧齐全，则证明 v20 缺失的 header/S1–S3 行文本不是未执行，而是绘制/扫描/覆盖/缓存等显示路径问题（待实机确认，不预推断）。


## 8. v21 构建记录、门禁修正与产物校验（2026-12-19，仅静态/CI；未实机）

### 8.1 Actions run 27 失败归档（不绕过）

- v21 初次提交 `b1bf1fd`（`fairlady v21: add early-VM substage markers and physmap alias diagnostics`）推送到 fork `luuuzzzz/UniXNU-fairlady` `bringup/m0-build-chain`，触发 xnu.yml run 27（id `50500641112`，job `155822994369`，macos-15-intel）。
- 结果：步骤 10 `Verify reference XNU 12377.121.6 source target (fail closed)` FAILURE，原文 `BLOCKED: v21 early screen C missing S4.1 VM_INIT_ENTRY`；步骤 11 Build / 12 Verify / 13 panic-entry 均 skipped；仅上传日志 artifact `fairlady-xnu-27`（id `17314659109`，3,702 B，digest `46083d1a…218ff`），**没有 v21 kernel.macho/payload**。失败日志原样归档：`gh-run-27/actions-run.log.zip`（67,891 B sha256 `e7f044fa2f13184b95d8250503df09b9710c9b66b1f2136e96e7363cc95ab020`）、`gh-run-27/0_build.txt`（211,529 B sha256 `ba02203b01f9f9ebce825c465f9e9a31fdcfdbedb701120579443f19f1a98577`）、步骤 10 日志（5,815 B sha256 `9c8e620ac89b8562085adf373bf0f6268bf0f4d7072b09ffcf2f059d0b1a9b30`）。
- 原因：这是新增 source-lock 门禁的字符串归属错误——`S4.1 VM_INIT_ENTRY`…`S4.10 ARM_VM_RET` 标签只存在于 patch 0003（`arm_vm_init.c`/`arm_init.c`），被误拿去断言 `fairlady_early_screen.c`；不是源码缺失，也没有放宽任何门禁的处理。

### 8.2 门禁位置修正（commit `d474f89`）

- 修正提交 `d474f89`（`fairlady v21: fix source-lock gate locations for S4.1-S4.10 markers`）：source-lock 的 `p3` 断言扩展为全部 `S4.1 VM_INIT_ENTRY`、`S4.2 ARGS_OK`、`S4.3 PT_INIT_OK`、`S4.4 PHYSMAP_OK`、`S4.5 MMU_SWITCHED`、`S4.6 PRE_PMAP_BOOT`、`S4.7 PMAP_BOOT_DONE`、`S4.8 DYN_L3_DONE`、`S4.9 VM_INIT_DONE`、`S4.10 ARM_VM_RET` 以及 `arm_vm_physmap_init`/`fairlady_early_screen_stage_vm`；`early_c` 只断言实际在该 C 文件内的 `FAIRLADY XNU V20`、`ULTRA-EARLY SCREEN MARKER`、`S1 START_ENTRY`、`FAIRLADY XNU V21`、`ULTRA-EARLY VM MARKER`、`fairlady_early_screen_stage_vm`、`fairlady_early_fb_pa`、`BAH=`、`dc cvac`。内核 verify 阶段原有全部 v20/v21 marker 字节串断言与所有 fail-closed 门禁原样保留；提交前本地模拟 source-lock 全部字符串检查 PASS。

### 8.3 Actions run 28 成功与产物

- run 28（id `50501586817`，run_number 28，head `d474f89`，job `155825935263`）于 2026-12-19T14:55:06Z–15:08:23Z 成功；步骤 10 source-lock、11 Build、12 Verify、13 panic-entry、14 Upload 全部 success，无跳过、无失败。日志归档 `gh-run-28/actions-run.log.zip`（419,658 B sha256 `5af5b4c5306622cd9f2c8fcd92b036d13fc18bc319fb362302506cfbf69930b2`）、`gh-run-28/jobs.json`（sha256 `4772caaa64606866486c35761044f5ca0c425f825d8593edae68eda1303c61a1`）。Artifact `fairlady-xnu-28`（id `17316130263`，15,309,213 B，digest `sha256:52f18183be64311d2759c7eaeb70ef667e582e12b4c87dffd8edb52b7ded34c3`），下载为 `gh-run-28/artifact/fairlady-xnu-28.zip`（sha256 与 digest 一致）并解包。
- `v21/kernel.macho`：21,138,024 B sha256 `5ad4688ab215e880c3527a1b2e69df428f285df42f4773d6f64d72526136f571`；thin arm64 MH_EXECUTE，UUID `c71f02b329653ecc93988915830464c4`，symbol_count 94,815，undefined=0，nextrel=0，nlocrel=113,594（与 v20 同源结构）。`v21/kernel.json`：7,837 B sha256 `79af77dfcac09b693a6f0483a3f7ad4e68bec9f6b69e205fa59d10b7ac531e42`，`loadable=true`、`runtime_qualified=true`、`instruction_relocation_complete=true`、`fairlady_v21_early_vm_markers=true`、`v21_missing_markers=[]`、`device_runtime_tested=false`，`source_only=true`、`apple_prelinked_kexts=0`、`prelink_used=false` 保持不变；未手改 kernel.json。
- `v21/unixnu.lock` 625 B sha256 `d0af551f1a9dcc900659cd175178c714ebbe243da03b94169cabef055a9e09a9`（与 run 24/26 相同）。CI 内 `payload/payload.img` 188,743,680 B sha256 `5893d54f7a8767f4cfecdb3393c09995f1709eb01377aacfc12ecc9c4d3be58f`；`payload/payload.json` 609 B sha256 `9f86a4b3c15f85188653009cddd09fc480782a06f8cd422393f2621f2cfa9a96`（kernel_sha256 一致，adt_sha256 `e0ec381f5441709a831047517ff0130e06c67719d180ae04c1dcbd8a949f39c1`，hardware_tested=false）。构建日志在 gh-run-28 artifact logs/ 内（actions-xnu12377-build.log 1,719,831 B sha256 `a35605308c01777806dd5bece1151c55922b1475f6ea99be33edb8c9d2999837`）。
- v11compat payload（复制 `/tmp/pr20` 到 `/tmp/pr21` 后仅替换 kernel/ADT，不改 repo `payload-root/`）：`v21/Mu-fairlady-payload-v21.img` 188,743,680 B sha256 `40cab60b123f3abb8baab477bdfe67bb98047e873776498e8fdf9a1a3ebf795b`；manifest `v21/v21-v11compat-manifest.json` 1,056 B sha256 `2846c45cbf6956e19e3ba5701c20022b4cab665a258c62b2c0627407e975de42`（kernel_macho 21,138,024 B sha256 一致；kernel_macho_adt 11,256 B sha256 `23277baf83319c9ec9b97c1299b8a9e217f84ff4197b322cf6fd262ce7c1c883`；content_bytes 21,270,407；RAMDisk/TrustCache=false；unixnu_toml_sha256 `f77e4ead…dbe3ce`；kernel_args `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic`；fastboot/board 容量均在限内；hardware_tested=false）。payload 内仍为 v20 同版 UniXNU.efi（95,232 B）、DarwinBoot.efi（25,600 B sha256 `86ae287e360abfe6e4a7768da5e6be804556ef7ce04fd746631ee674293b30a9`）、unixnu.toml（295 B）。`v21/payload.json` 609 B sha256 `9f86a4b3c15f85188653009cddd09fc480782a06f8cd422393f2621f2cfa9a96`（即 CI payload.json，记录 CI payload_sha256 `5893d54f…3be58f`；本地 v11compat 镜像以 manifest 的 40cab60b…795b 为准）。Windows 重打包/同步尚未进行（待下一节同步记录）。
- 二进制字符串断言复核：在 `kernel.macho` 中逐条查到 `FAIRLADY XNU V20`、`FAIRLADY XNU V21`、`ULTRA-EARLY SCREEN MARKER`、`ULTRA-EARLY VM MARKER`、`S1 START_ENTRY`、`S2 ARM_INIT`、`S3 PE_PLATFORM`、`S4 PRE_VM_INIT`、`S4.1 VM_INIT_ENTRY`、`S4.2 ARGS_OK`、`S4.3 PT_INIT_OK`、`S4.4 PHYSMAP_OK`、`S4.5 MMU_SWITCHED`、`S4.6 PRE_PMAP_BOOT`、`S4.7 PMAP_BOOT_DONE`、`S4.8 DYN_L3_DONE`、`S4.9 VM_INIT_DONE`、`S4.10 ARM_VM_RET`、`S5 PE_IOKIT`、`S6 LOGO_CALL`、`S7 LOGO_BODY`、`BAH=`。`dc cvac` 是汇编指令而非 ASCII 字符串，故不在字节串扫描内；Capstone 反汇编在合并后的 `_screen_stage`（VA `0xfffffff007553a58`）内确认 `dsb sy` @ `0xfffffff007555568`（exec RVA `0x23d568`）、`dc cvac, x8` @ `0xfffffff007555598`（exec RVA `0x23d598`）、`dsb sy` @ `0xfffffff0075555a8`（exec RVA `0x23d5a8`）。

### 8.4 v21 符号/RVA 与调用点（capstone + Mach-O symtab；VM base `0xFFFFFFF007004000`，`__TEXT_EXEC` base `0xFFFFFFF007318000`）

| 符号 | VA | VM RVA | `__TEXT_EXEC` RVA | fileoff |
| --- | --- | --- | --- | --- |
| `_fairlady_early_entry` | `0xfffffff007564520` | `0x560520` | `0x24c520` | `0x560520` |
| `_fairlady_early_entry_c` | `0xfffffff007555a98` | `0x551a98` | `0x23da98` | `0x551a98` |
| `_fairlady_early_screen_stage` | `0xfffffff007553920` | `0x54f920` | `0x23b920` | `0x54f920` |
| `_fairlady_early_screen_stage_vm` | `0xfffffff0075555e4` | `0x5515e4` | `0x23d5e4` | `0x5515e4` |
| `_fairlady_early_screen_stage_alias` | `0xfffffff007555748` | `0x551748` | `0x23d748` | `0x551748` |
| `_fairlady_early_set_vm_alias` | `0xfffffff0075555cc` | `0x5515cc` | `0x23d5cc` | `0x5515cc` |
| `_fairlady_early_fb_pa` | `0xfffffff007555898` | `0x551898` | `0x23d898` | `0x551898` |
| `_fairlady_screen_stage_kva` | `0xfffffff0075558a4` | `0x5518a4` | `0x23d8a4` | `0x5518a4` |
| `_fairlady_early_bootstrap_map` | `0xfffffff007557398` | `0x553398` | `0x23f398` | `0x553398` |
| `_arm_init` | `0xfffffff007552bec` | `0x54ebec` | `0x23abec` | `0x54ebec` |
| `_arm_vm_init` | `0xfffffff0075582f4` | `0x5542f4` | `0x2402f4` | `0x5542f4` |
| `_vc_fairlady_screen_stage` | `0xfffffff0075234d0` | `0x51f4d0` | `0x20b4d0` | `0x51f4d0` |
| `_vc_fairlady_boot_logo` | `0xfffffff0075234f0` | `0x51f4f0` | `0x20b4f0` | `0x51f4f0` |
| `_PE_init_platform` | `0xfffffff007c025fc` | `0xbfe5fc` | `0x8ea5fc` | `0xbfe5fc` |
| `_PE_init_iokit` | `0xfffffff007c021a0` | `0xbfe1a0` | `0x8ea1a0` | `0xbfe1a0` |

- `_arm_init`（VA `0xfffffff007552bec`）内 BL 调用序列：`fairlady_early_screen_stage`@fn+0x48（S2）、`fairlady_early_screen_stage`@fn+0x1e4（S3）、`_PE_init_platform`@fn+0x1f0、`fairlady_early_screen_stage`@fn+0x518（S4 PRE_VM_INIT）、`_arm_vm_init`@fn+0x528、`fairlady_early_screen_stage_alias`@fn+0x538（S4.10 ARM_VM_RET）——与设计一致。
- `_arm_vm_init`（VA `0xfffffff0075582f4`）内 BL 调用序列：`fairlady_early_screen_stage`@fn+0x44（S4.1）、@fn+0xf4（S4.2）、@fn+0x9ac（S4.3）、`fairlady_early_fb_pa`@fn+0xaa4、`fairlady_early_set_vm_alias`@fn+0xab0、`fairlady_early_screen_stage`@fn+0xac0（S4.4）；随后 `fairlady_early_screen_stage_vm`@fn+0xb44（S4.5）、@fn+0xeb0（S4.6）、@fn+0xecc（S4.7）、@fn+0x1048（S4.8）、@fn+0x11f4（S4.9）。S4.4 仍在切换前低 PA；S4.5 起全部走 `stage_vm` high-KVA alias + clean cache 路径，静态与设计一致。

### 8.5 未实机声明

设备在 v20 运行后 USB 持续消失，本轮无 adb/fastboot 连接，未做任何 v21 实机测试、未触发 fastboot、未写 UFS/GPT、未重分区、未 flash/erase、未持久化 set_active、未改厂商 PE32。S4.1–S4.10、1536 vs 2640、header/S1–S3 缺失仍待 v21 实机照片分流；`device_runtime_tested=false`，不推断苹果标/桌面/挂根。

### 8.6 双端同步与校验（2026-12-19，VM + Windows）

- 同步包 `v21_sync_20261219.tar.gz`（15,723,860 B sha256 `572d908ada1bd61d9b7076e0c23254d744cec52f7dfa96e18953e12fc78aacd6`，CDN `https://aka.doubaocdn.com/s/TEeL9Y3HsA`）含 porting.toml、board.toml、本 doc、xnu.yml、build/qualify 脚本、fairlady_early_screen.c、0003 patch、v21 产物与 gh-run-27/28 日志；VM 与 Windows repo（`C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady`）14 个关键文件 SHA-256 逐一相同（porting e4ac650d…、board 604382ee…、doc 37174fc7…、xnu.yml 1f02d21b…、early_screen.c 73ba55a7…、0003 c7cd91be…、kernel.macho 5ad4688a…、payload 40cab60b…）。Windows 同步后未重打包，v21/Mu-fairlady-payload-v21.img 与 manifest 与 VM 同哈希。
- VM 校验：tomllib 解析 porting.toml/board.toml 通过；PyYAML xnu.yml 通过（jobs=['build']）；`validate_fairlady_config.py` 全 PASS（11 verified resources / 11 pins）；`scripts/test-adt.py` 5/5 OK；`scripts/test-upstream.py` 6/6 OK（含预期 `error: unrecognized input` 后 OK）。Windows 校验：tomllib 解析 porting.toml/board.toml 通过（areas 18，diagnostics findings 23/limits 1/next_action 2，board source_only=True）；`validate_fairlady_config.py` 全 PASS（同 11/11）；`scripts/test-adt.py` 5/5 OK；`scripts/test-upstream.py` 因 Windows 主机当前无 git.exe（FileNotFoundError [WinError 2]，where git 无结果）1 个测试环境错误，非代码/配置断言失败，以 VM 6/6 与 CI run 28 通过为准；Windows Python 未做 YAML 解析（无 PyYAML 时以 VM YAML 校验为准）。`device_runtime_tested` 保持 false。
