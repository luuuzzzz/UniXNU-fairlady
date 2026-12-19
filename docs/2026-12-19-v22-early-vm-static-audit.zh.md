# fairlady v22 早期 VM 诊断：v21 停点、ADT 占位、BAH=0 与 marker 设计（2026-12-19）

范围：OnePlus 15T / fairlady（PLZ110）、xnu-12377.121.6（Darwin 25.6.0）、annibale kernel `8ef044f2` / userland `9d1d5bcc`、`source_only=true`、`apple_prelinked_kexts=0`。本轮只做静态核对、代码/门禁修改、CI 构建、payload 打包与文档同步；不改厂商 PE32、不写内置存储/UFS/GPT、不重分区、不 flash/erase、不持久化 `set_active`。**设备当前离线，没有 v22 实机数据；未实机前不推断苹果标、桌面、挂根或实机结果。** `device_runtime_tested` 保持 `false`。

## 1. v21 实机输入与照片复读（证据边界）

- v21 实机 RAM-only 一次（v11 `Mu-fairlady.img` → `fairlady-uefi` → stage v21 payload → `oem ramdisk`，无 UFS/GPT 写、无 flash/erase）照片 `v21/IMG_0496.JPG`（3024×4032，原 `https://aka.doubaocdn.com/s/7Zr0v5oVHK`）：屏幕可见 `LAST STAGE S4.3`、`S4.3 PT_INIT_OK`、`BAH=0 H=2640 W=1216 R=4864`；上半屏深蓝清屏 + 黄色 footer 顶线 + 右上 7 个彩色 trace 方块；下半屏残留 UniXNU 菜单残帧（`UniXNU in 1`、`S`、`Up/Down: select Enter: boot 1-9:`、`boot entry Esc: stop timer`、`drivers 1 loaded / 0 failed kits 0`、`acpi 0` 与固件 `tz_armv8_smc_call failed`/`DBI dump`/`App Log Flush : 0 ms` 文本）。无 S4.4/S4.5–S4.10、无苹果标、无 panic 文本或异常寄存器。
- 用户已确认：v20 期间由照片几何反推的 `1536` 是照片/几何误判；v21 footer 的 `H=2640 W=1216 R=4864` 说明有效 geometry 正确。
- v21 照片行距复测（静态几何推断，尚未由硬件寄存器或 boot_args 实读证实）：UniXNU 底部文本行局部 scale≈1.583 px/row；把 `Up/Down` 映射到 UniXNU `Ui.c` 的 `FooterTop=2640−82−6×76=2102`、status line1 起点 `2102+2×76=2254` 后，v21 代码 footer 黄线 y=2360 出现在照片对应屏幕行约 1336，即偏移 **K≈1024 rows**。若真实 scanout 基址 S = `0xFC300000 + 1024×4864 = 0xFC7C0000`：
  - v21 清屏写 `0xFC300000..+2640×4864` 覆盖到 S 起 screen row 0..1615（上半屏深蓝），未覆盖 screen row 1616..2639（下半屏旧 UniXNU 残帧），与照片吻合；
  - S1–S4.3 的正文行 y=64..802 落到 screen 负行不可见；S4.3 footer（代码 y=2360..2579）落到 screen 1336..1555 可见；
  - 若 S4.4 `arm_vm_physmap_init` 已执行，会在同 footer 位置出现绿色 `S4.4 PHYSMAP_OK`；照片没有，因此静态上高度指向 **S4.3 之后、S4.4 之前异常/静默停止**（不是“未执行到 S5”那么简单）。
- `K≈1024`、S=`0xFC7C0000` 是照片几何强推断，不是已读取的 GOP/DSI 寄存器值。v22 以只读 RAM 探针 + 屏显 raw boot_args/FB/PRB/USE 实机确认，不把推断写成事实。

## 2. boot_args / Video 布局、DarwinBoot 写入与 `BAH=0` 静态调查

### 2.1 布局核对（xnu-12377.121.6 与 DarwinBoot）

| boot_args 偏移 | 字段 | DarwinBoot 写入/依据 |
| --- | --- | --- |
| 0x00 / 0x02 | Revision / Version (u16,u16) | `Boot()` 写 `Revision=2`、`Version=2`，有效首 4 字节 u32=`0x00020002` |
| 0x04 | Padding (u32) | 结构对齐填充 |
| 0x08 | virtBase | `Kernel.Base` |
| 0x10 | physBase | `Address`（AllocateWindow 选出的实际窗口起始 PA） |
| 0x18 | memSize | `WindowSize` |
| 0x20 | topOfKernelData | `Address + Used` |
| 0x28 | Video[0] v_baseAddr | `Gop->Mode->FrameBufferBase`（DarwinBootVideoFromGop 校验 BGRX8、非零分辨率、stride≥width、FrameBufferSize 足够） |
| 0x30 | Video[1] v_display | 1 |
| 0x38 | Video[2] v_rowBytes | `PixelsPerScanLine * 4` |
| 0x40 | Video[3] v_width | `HorizontalResolution` |
| 0x48 | Video[4] v_height | `VerticalResolution` |
| 0x50 | Video[5] v_depth | 32 |
| 0x58 / 0x5c | MachineType / TreePadding | 0 |
| 0x60 | DeviceTree | `Kernel.Base + TreeAddress - Address` |
| 0x6c | CommandLine[1024] | kernel args |
| 0x478 | memSizeActual | `WindowSize` |
| 0x480 | sizeof | `STATIC_ASSERT` 与 XNU `boot.h` 一致 |

定论：`Video` 在 `boot_args+0x28`，`v_height` 确在 **`[x0+0x48]`**；DarwinBoot `Boot()` 用 `CopyMem(Args->Video, Video, sizeof(Video))` 原样复制 6 个 u64，并写 Revision/Version=2/2。v19 实机屏幕日志也记录 `DARWINBOOT: video base=0xFC300000 display=1 row=4864 width=1216 height=2640 depth=32` 与 `inputs validated; exiting boot services`，证明该版 DarwinBoot 确实把高度 2640 写入 Video 数组（v11compat 的 DarwinBoot.efi 25,600 B sha256 `86ae287e…` 在 v19/v20/v21 相同）。未发现结构版本、偏移或填充不匹配。

### 2.2 v21 反汇编：`BAH=0` 是怎么显示的

- `fairlady_early_entry`（VA `0xFFFFFFF007564520`，VM_RVA `0x560520`）：`msr daifset,#0xf` → `mov x19,x0` → 若 `x0!=0` 且 `x0>>34==0`（即 x0<16 GiB）读 `[x0+0x28]`/`[x0+0x38]` 画品红块 → 切 early stack → `mov x0,x19; bl fairlady_early_entry_c`；x0 在汇编路径未被改写。
- `fairlady_early_entry_c`（VA `0xFFFFFFF007555a98`，VM_RVA `0x551a98`）机器码：
  - `str wzr,[x12,#0xdc4]` 先把 `g_ba_raw_height=0`；
  - `sub x13,x0,#0x100,lsl#12`；`mov x14,#0x3ffffffff; movk x14,#0xffef,lsl#16`（x14=`0x3FFEFFFFF`）→ 等价门槛 `0x100000 <= boot_args_pa < 0x400000000`（16 GiB）；
  - 门槛通过才 `ldr x9,[x0,#0x48]` 并 `str w9,[x12,#0xdc4]`（`g_ba_raw_height`，符号地址 `0xFFFFFFF00803bdc4`）；门槛失败则保持 0；
  - footer 显示代码 `ldr w2,[x8,#0xdc4]` 后 `draw_dec "BAH="`；`g_ba_raw_height` 紧邻 `g_trace_colors[24]` 之前（`bdc8` 起），trace 写入从 `bdc8 + count*4` 开始、count 从 0 递增且 `cmp count,#0x17` 限长，静态未见覆盖 `bdc4` 的路径。
- 因此 v21 `BAH=0` 的静态含义只有两类：(a) 门槛未通过，C 根本没读 raw Video（x0 不是物理 boot_args 指针、为 0、或 >=16 GiB 高地址/被改写）；(b) 门槛通过但 `[x0+0x48]` 实际为 0 或被后续改写。**在未读回 x0/raw 之前不能说 raw height 是 0，也不能说 fallback 2640 掩盖了“raw 字段为 0”**；准确表述是：v21 fallback/sanitize 在 raw 无效时仍显示 H=2640，掩盖的是“raw 读取是否成功”，而 H/W/R/K 几何又指向实际 fb 与 fallback 不同，二者矛盾需实机 raw 数据区分。
- 另记录 v19 照片日志的 args/entry 为只读历史证据，不据此推断 v22；v19 与 v21 的 Mach-O 段跨度不同（v19 `0x29e4000`、v21 `0x29ec000`，DarwinBoot `ArgsAddress=ALIGN16K(Address+End−Base)` 会随内核段大小变化），所以 v21 的 x0 实际值必须由 v22 屏显验证。

### 2.3 v22 的 raw / recovery 诊断设计

- `fairlady_early_entry_c` 仅在 `0x100000 <= boot_args_pa < 0x1000000000`（64 GiB）内读取；先读 `orig_r0 = ba[0]`，检查其低 32 位是否为 `0x00020002`；是则 `FB_USE_RAW` 并读 `Video/physBase/memSize`。
- 即使 orig 无效，也执行 `fairlady_recover_args_pa(kernel_pa)`：运行时取 `&_mh_execute_header`（MMU off 时 adrp/add PC-relative 得物理 Mach-O 头 PA），校验 `0xFEEDFACF`、`ncmds/sizeofcmds` 边界，遍历 LC_SEGMENT_64（cmd 0x19，vmsize≠0）求 `min(vmaddr)` 与 `max(vmaddr+vmsize)`，按 DarwinBoot 公式 `A2=ALIGN16K(KPA + maxend − minaddr)` 试读 `*(u64*)A2`；低 32 位为 `0x00020002` 才认为 recovery 成功，返回 `A2/AR0` 并作为 raw 来源（`FB_USE_RAW|FB_USE_RECOVERED`）。不依赖硬编码 args 地址，不写 UFS。
- 屏显诊断带（代码行 y=1036..1314，黑底橙顶线）固定 7 行 + SUB 行：`BA=`/`R0=`（16 hex，原始 x0 与 `[x0]`）、`KB=`（运行时 `_mh_execute_header` PA）、`A2=`/`AR0=`（Mach-O 恢复候选与首 qword）、`RAW FB=`/`W/H`、`RAW R=`/`D`/`PRB=`、`RAW PB=`/`MS=`（9 hex，支持 `0x130000000`）、`DRAM B=`/`S=`（arm_init 读到的 gDramBase/gDramSize）、`USE=`/`M=`（bits：1 fallback、2 raw、4 probe、8 recovered、16 probe-or-raw）/`SEL=`。footer 扩展为 `BAH/H/W/R` + `FB/PRB` 行并保留 40 格 trace（8×5）；`USE/M/SEL` 与 `FB/PRB` 可直接区分“x0 被门槛拒绝/恢复成功/raw 真为 0”。
- `screen_stage` 每次重绘诊断带 + footer；新增 `fairlady_early_screen_substage(stage,label)` 在固定行 y=1276..1310 显示 `SUB <label> N=<count>` 并计数（不挤占 footer trace）；`fairlady_early_set_dram(base,size)` 在 arm_init 设置 gDramBase/gDramSize/pmap_first_pnum 后更新诊断带；`fairlady_early_fb_pa()` 返回选定的/probe base。

## 3. ADT `/chosen` 非零占位修正与 arm_vm_init 前置条件

### 3.1 v22 ADT 变更（zero sentinel，不盲改 owned_memory_size）

- v21 之前 `board.toml [payload] dram_size="0x80000000"`，ADT `/chosen` 写 `dram-base=0x80000000,dram-size=0x80000000`（sheng 占位）。DarwinBoot `Boot()` 只在 Tree 复制后的 `/chosen` 两属性 **均为 0** 时才把 `Address`/`WindowSize` 回写（`WriteUnaligned64(TreeAddress+DramOffsets...)`）；非零占位会被 XNU `arm_init.c` 读成 `gDramBase=gDramSize=0x80000000`、`pmap_first_pnum=atop(0x80000000)=0x80000`，与 boot_args `physBase=0x0C0004000`（v19/v20 观测）/`memSize=0x130000000` 以及真实 DRAM 窗口不一致。
- v22 `board.toml`：`[payload] dram_size="0x0"`，`["payload"."adt"] dram_base="0x0"`；`owned_memory_size` 保持 `"0x130000000"` 不盲改；`cpu_regs="0"`、`defaults.u32.vmm-present=1`、`chosen.u32.kernel-ctrr-to-be-enabled=0` 不变；`[userdata]` 保持 unresolved，无伪造 LBA/UUID。
- `scripts/make-fairlady-adt.py` 默认 `--dram-base 0 --dram-size 0`，新增半零配对 `ValueError`（两者必须同零或同非零，模拟 DarwinBoot 回写契约）及 u64 校验；`tools/build-fairlady-payload.py::regenerate_adt` 解码 `/chosen` 后 fail-closed：属性存在、8 字节、半零失败、必须匹配 board 期望（`dram_base` / `payload.dram_size`）；zero 打印 sentinel 提示，非零打印需真机只读确认。`scripts/test-adt.py` 覆盖默认 0/0、半零双向拒绝、显式非零透传、u32 冲突、board 断言。本地运行 5/5 OK；payload builder 实测 zero 生成 ADT `/chosen` `dram-base=0,dram-size=0,darwinboot-memory-size=0x130000000`，把 board 改成半零 `dram_base=0x80000000,dram_size=0` 被同一路径拒绝。
- 运行期预期（未实机确认）：DarwinBoot 看到两属性全零，把实际 `Address`/`WindowSize` 写入 Tree 的 `/chosen`；XNU `arm_init` 得到 `gDramBase=Address`、`gDramSize=WindowSize`、`pmap_first_pnum=atop(Address)`，与同一 boot 的 boot_args `physBase=Address`/`memSize=WindowSize` 一致。v22 屏显 `DRAM B/S`、`RAW PB/MS` 用于实机确认；真实 `/memory/reg` 仍无节点/未核对，**不能把占位或 boot_args 窗口写成真实 DRAM 拓扑**。

### 3.2 `arm_vm_init` 对 gDramBase/gDramSize 与非零占位的处理（静态）

- `arm_init.c` 在 `arm_vm_init` 前读取 `/chosen` 的 `dram-base`/`dram-size` 并设置 `gDramBase`、`gDramSize`、`pmap_first_pnum=atop(gDramBase)`；v22 patch0004 在此之后、S4 marker 前调用 `fairlady_early_set_dram`。
- `arm_vm_init.c` 的 `arm_vm_init` 主路径（本构建无 `HAS_MTE`）**不直接使用** `gDramBase/gDramSize`；二者只在 `#if HAS_MTE` 分支参与 `physmap_end += gDramSize/MTE_PAGES_PER_TAG_PAGE`。因此 v21 的非零占位不是 S4.3 之前/physmap 构建的直接寄存器输入；但 `pmap.c`（约 line 1932）在后续 `pmap_bootstrap`/pmap 初始化检查 `if (!gDramBase || !gDramSize) panic` 并用于 `is_dram_addr`，`pmap_first_pnum` 也是后续内存管理基础。v22 清零让 DarwinBoot 回写与 boot_args 同源的 Address/WindowSize 是 ABI 正确性修复，不宣称它单独修复 S4.3 停点。
- `arm_vm_init` 参数前置条件（静态）：`gPhysBase=args->physBase`、`real_phys_size=args->memSize`、`gPhysSize/mem_size=((gPhysBase+args->memSize)&~PAGE_MASK)-gPhysBase`、`mem_actual=args->memSizeActual?:mem_size`；若 `xmaxmem`/`memory_size` 非零且 `mem_size>memory_size` 会截断并设 `max_mem_actual`。`physmap_base` 受 early_random slide 影响，`physmap_end=physmap_base+real_phys_size+PTOV_TABLE_SIZE*ARM_TT_TWIG_SIZE`（非 XNU_MONITOR、非 ARM_LARGE_MEMORY）。若 `Address=0x0C0004000`、`memSize=0x130000000`（v19/v20 观测窗口，v22 需实机 RAW PB/MS 复核），窗口 `[0x0C0004000,0x1F0004000)` 覆盖 framebuffer `0xFC300000` 以及推断的 `0xFC7C0000`；`xmaxmem` 的实际值未屏显，v22 的 RAW PB/MS 与后续 S4.5 debug 可提供证据。
- `dram_size=0x80000000`（2 GiB）与 `owned_memory_size=0x130000000`（4.75 GiB）不一致、`/memory/reg` 缺失、`/cpus/cpu0` 只有 timebase-frequency=19200000 而缺 clock/bus/memory/peripheral/fixed-frequency、framebuffer claimed window 等仍列为待真机只读核对项；v22 不修改 `owned_memory_size`、不造 `/memory/reg`、不写 UFS。

## 4. v21 `S4.3 → S4.4` 精确静态路径与 RVA（未修改 v21 二进制，仅反汇编/符号）

VM base `0xFFFFFFF007004000`；以下 VM_RVA = VA − VM base。`arm_vm_physmap_init` 在本构建被内联进 `_arm_vm_init`，所以没有独立符号。

| 顺序 | VA | VM_RVA | 动作/调用目标 | 备注 |
| --- | --- | --- | --- | --- |
| 1 | `0xFFFFFFF007558CA0` | `0x554CA0` | `bl _fairlady_early_screen_stage`（w0=0x2b=43） | v21 最后可见 S4.3；此前 `arm_vm_init` 已完成 gVirtBase/gPhysBase/real_phys/… 与页表初建 |
| 2 | `0xFFFFFFF007558CA4..0x554CD8` | `0x554CA4..0x554CD8` | 清零栈上 `temp_ptov_table[8]`，取 `x1=gVirtBase`、`x2=segLOWEST−gVirtBase`、`x0=sp+0x30` | 内联 `arm_vm_physmap_init` 开头 |
| 3 | `0xFFFFFFF007558CDC` | `0x554CDC` | `bl _arm_vm_physmap_slide`（VA `0xFFFFFFF00755A080`，VM_RVA `0x556080`） | 第一次 slide（low: gVirtBase..segLOWEST）；v22 插入 S4.61/4.62/4.63、S4.44–4.48、SUB 4.51–4.54 |
| 4 | `0xFFFFFFF007558CEC..0x554D10` | `0x554CEC..0x554D10` | 读 `args->topOfKernelData`（`[x25,#0x20]`）；`bl _phystokv`（VA `0xFFFFFFF0075574A8`，VM_RVA `0x5534A8`）；算 size；设 w3=1,w4=0,w5=1,w6=3 | 准备 granular RWNX 区间 |
| 5 | `0xFFFFFFF007558D14` | `0x554D14` | `bl _arm_vm_page_granular_prot`（VA `0xFFFFFFF0075599B4`，VM_RVA `0x5559B4`） | 该 wrapper 内调 `_arm_vm_page_granular_helper`（VA `0xFFFFFFF007559C88`，VM_RVA `0x555C88`）与 `_arm_kva_to_tte`/`_alloc_ptpage` |
| 6 | `0xFFFFFFF007558D40` | `0x554D40` | `bl _arm_vm_physmap_slide`（第二次 high: topOfKernelData+gVirtBase−gPhysBase，长度 real_avail_end−top） | 第二次 slide；仍走同一函数 |
| 7 | `0xFFFFFFF007558D44` | `0x554D44` | `b 0xFFFFFFF007559628` | 跳到 out-of-line 尾部断言 |
| 8 | `0xFFFFFFF007559628..0x559654` | `0x555628..0x555654` | 读 `ptov_index`，算 `temp[ptov_index−1].va+.len`，与 `physmap_end` 比较；`b.ls` 通过则去 `0x558D48`，否则 `bl _arm_vm_init.cold.17`（VA `0xFFFFFFF007CC4CB0`，VM_RVA `0xCC0CB0`） | 断言失败→panic 冷路径；v21 console 未初始化，屏幕可能只剩 S4.3 且无 panic 文本 |
| 9 | `0xFFFFFFF007558D5C` | `0x554D5C` | `bl _qsort`（VA `0xFFFFFFF0079D92B4`，VM_RVA `0x9D52B4`）；比较器 `_cmp_ptov_entries`（VA `0xFFFFFFF00755A274`，VM_RVA `0x556274`） | 排序 temp_ptov_table |
| 10 | `0xFFFFFFF007558D60..0x558D94` | `0x554D60..0x554D94` | 内联 vector 拷贝 temp→`ptov_table`（`0xFFFFFFF0071EA048`） | memcpy 已内联，无调用 |
| 11 | `0xFFFFFFF007558D98` | `0x554D98` | `bl _fairlady_early_fb_pa`（VA `0xFFFFFFF007555898`，VM_RVA `0x551898`） | 返回 g_fb_base（v22 为 probe/raw/fallback 选定值） |
| 12 | `0xFFFFFFF007558D9C..0x558DA4` | `0x554D9C..0x554DA4` | `bl _phystokv` 得 fb KVA；`bl _fairlady_early_set_vm_alias`（VA `0xFFFFFFF0075555CC`，VM_RVA `0x5515CC`） | 保存 alias 供 S4.5+ 使用 |
| 13 | `0xFFFFFFF007558DB4` | `0x554DB4` | `bl _fairlady_early_screen_stage`（w0=0x2c=44） | S4.4 PHYSMAP_OK；v21 照片未出现 |

结论（静态，不等于实机已证实）：v21 停在 S4.3 之后、S4.4 之前的窗口内，候选依概率为：`arm_vm_physmap_slide`（RVA `0x556080`，第 3/6 步；含 `ptov_index>=8 panic`、页对齐 assert、计算 temp 项）、`arm_vm_page_granular_prot`（RVA `0x5559B4`）及其 `arm_vm_page_granular_helper`（RVA `0x555C88`；含 ragged 分支 `pa>=real_avail_end return`、`arm_kva_to_tte`、`assert(!kva_active)`、`alloc_ptpage`、PTE loop、`update_or_defer_tte`、contiguous hint assert、deferred TTE 原子写）、第 8 步 `temp[ptov_index−1]` 范围断言 cold17（RVA `0xCC0CB0`）、`_qsort`（RVA `0x9D52B4`）。第 9–12 步是无分支拷贝/两次小调用，概率较低但不是零。S4.3 之前没有切换 MMU（`arm_vm_init` 切换在更后面的 S4.5 前），所以此窗口内异常是“MMU off 下静默挂起/异常向量未上屏”，不是 post-TTBR0 写屏失败。v22 patch0004 正是把上述每一步拆成 S4.31–S4.63 + SUB 行，并用 `arm_vm_init` 外 S4.4 marker 判断是否走出窗口。

### 4.1 v22 patch0004 marker 映射（arm_init.c / arm_vm_init.c）

| Marker | 位置（来源函数/调用点） |
| --- | --- |
| S4.0 PRE_VM_INIT | arm_init.c 设置 gDramBase/gDramSize/pmap_first_pnum 后，`arm_vm_init` 前（v20 已有，v22 前先 `fairlady_early_set_dram`） |
| S4.1 VM_INIT_ENTRY / S4.2 ARGS_OK / S4.3 PT_INIT_OK | arm_vm_init 入口 / args 校验后 / 页表构建后（v21 已有） |
| S4.31 PHYSMAP_ENTER / S4.32 SLIDE_LOW / S4.33 GRAN_RWNX / S4.34 SLIDE_HIGH / S4.35 PTOV_RANGE / S4.36 PTOV_SORT / S4.37 PTOV_COPY / S4.38 PHYSMAP_DONE | 非 XNU_MONITOR 分支 `arm_vm_physmap_init`：进入、两次 slide 前后、granular RWNX 前后、范围断言、qsort、拷贝、完成 |
| S4.40 PHYSMAP_RET / S4.41 ALIAS_SET | arm_vm_init 内 `arm_vm_physmap_init` 返回后 / 设置 vm alias |
| S4.44 PGRAN_ENTER / S4.45 PGRAN_HEAD / S4.46 PGRAN_LOOP / S4.47 PGRAN_TAIL / S4.48 PGRAN_DONE | `arm_vm_page_granular_prot` 入口、size==0 前/头 helper/主循环/尾 helper/结束 |
| S4.51 PHELP_ENTER / S4.52 PHELP_TTE / S4.53 PHELP_PTES / S4.54 PHELP_DONE | `arm_vm_page_granular_helper` 内，**substage 行**（固定 y1276，显示 `SUB label N=count`） |
| S4.61 SLIDE_ENTER / S4.62 SLIDE_PROT / S4.63 SLIDE_DONE | `arm_vm_physmap_slide` 入口、调用 granular_prot 前、完成；两次 slide 共享同一 label/颜色，SUB 行计数区分调用次数 |
| S4.4 PHYSMAP_OK（v21 已有） | arm_vm_init 内 physmap 完成/alias 后；S4.5 MMU_SWITCHED、S4.6 PRE_PMAP_BOOT、S4.7 PMAP_BOOT_DONE、S4.8 DYN_L3_DONE、S4.9 VM_INIT_DONE、S4.10 ARM_VM_RET 仍保留 |

说明：patch0004 只修改非 `XNU_MONITOR` 的 `arm_vm_physmap_init` 分支（v21 二进制无 `arm_vm_page_granular_RWNX` 符号，确认该构建走非 MONITOR 路径）。patch0004 在 arm_vm_init.c 顶部新增 extern 与 v21 原有 `extern fairlady_early_screen_stage` 类型相同，重复声明合法（如目标编译器告警可后续清理，不影响语义）。`fairlady_early_set_dram` 在 arm_init.c 新增 extern 并调用，用于屏显实际 gDramBase/gDramSize。

## 5. framebuffer 映射、实际 scanout 探针与 screen_stage 可见性

- 切换前：DarwinEnter 清 SCTLR_EL1 M/C/I；`_start`→`fairlady_early_entry` 写 PA；`start_first_cpu` 建 V=P/KVA bootstrap 表，`fairlady_early_bootstrap_map` 对 `g_fb_base` 覆盖的 2 MiB L2 entry 写 WC attribute block（仅补/覆 framebuffer 范围，不动其余表）；S2/S3/S4 在 TTBR0 低地址恒等映射下写屏。v22 的 `g_fb_base` 在进入 C 首轮绘制前由 probe 选定，`fairlady_early_bootstrap_map` 读取 `g_fb_base`，所以映射跟随 probe 基址。
- 切换后：`arm_vm_init` 调用 `set_mmu_ttb_alternate(cpu_ttep)` 设 TTBR1 新 KVA 表、`set_mmu_ttb(invalid_ttep)` 清低地址 TTBR0 并 flush TLB；低 PA 恒等映射失效。v21/v22 在 S4.4 附近用 `phystokv(fairlady_early_fb_pa())` 记录 alias；S4.5+ 走 `fairlady_early_screen_stage_vm` → `g_fb_alias`（高 KVA physmap，Normal Write-Back? 实际由 ptov 映射属性决定），每次绘制后 `dsb sy` + 对覆盖行 64B `dc cvac` 清理。若 S4.5 之后写屏失败，需区分“未执行到 S4.5”与“执行后写屏失败”：v22 的 footer trace 含 S4.5 色块、S4.4/4.5 文字与 `SUB` 行；同时 S4.5 前 S4.4 已可见可证明进入切换前。若 arm_vm_init 内异常在 S4.3→S4.4 间，根本还没到 MMU 切换，不存在“map 未建”假阴性（S4.3 已成功写屏说明 TTBR0 mapping 对 fallback base 有效；但若 probe base 与实际 scanout 不一致，会表现为错位而非完全不可见）。
- `fairlady_probe_fb_base`（v22）：只读扫描 `[0xFB000000,0xFE000000)`，步长 0x1000，候选上限约束 `a+FB_PROBE_MAX_READ<=0xFE000000`（`FB_PROBE_MAX_READ=2490*4864+4848=0xB8E1F0`，避免从尾段越界读）；每个候选采样 14 个 y（20,210,…,2490）× 左右 x=4（+16 B）/x=1211（+4844 B）共 28 个 u32，等于 UniXNU `mBackground=PIXEL(0x0B,0x0C,0x0F)`→u32 `0x000B0C0F` 的命中数 ≥26 即返回该候选；在清屏前运行。命中时 `g_fb_base=probe`, `FB_USE_PROBE`；未命中且 raw 有效保留 raw；否则 fallback `0xFC300000` + `FB_USE_FALLBACK`。设计目的：用 UniXNU 已知全屏底色做实际 scanout 探针，不依赖对 `0xFC7C0000` 的硬编码假设。风险：若固件/UI 改变背景色或边缘被全宽面板覆盖可能探不到，v22 诊断带 `PRB/RAW FB/USE` 会显示；probe 只读 RAM/MMIO，不写 UFS/GPT。
- screen_stage 绘制顺序（v22）：清屏 `0xFF101820`（64-bit 循环）→ 顶部黄条 y0..17、蓝条 y30..37 → 品红 48×48 swatch（`width−88,64`）→ 标题 `FAIRLADY XNU V22` y64、`ULTRA-EARLY SCREEN MARKER` y196、`BA=0X… FB=0X… W=… H=…` y300、`DPI=32 ROW=… M=…` y360、y760..767 蓝线 → 诊断带（y1036..1314，黑底橙线 + 7 行）→ 每 stage 追加 stage 行（y=430+62×g_stage_lines，限制在 footer 上方）→ footer（y=height−280，高 220，标题 y+32、label y+100、`BAH/H/W/R` y+154、`FB/PRB` y+186，40 格 trace 8×5 位于右上）。footer 黑底 y2360..2579；v22 诊断带 y1036..1314 专门放在“若 offset1024 仍存在，会落到 screen12..290 顶部可见”的位置；若 probe 成功且 base 正确，则诊断带正常位于屏幕中部、footer 在下部。
- v21 只有 S4.3/footer 可见的原因（静态几何解释）：如果实际 scanout S≈`0xFC7C0000` 而 v21 全画在 fallback `0xFC300000`，所有内容整体上移 1024 行；S1–S4 行 y64..802 落到负行不可见，footer y2360 落到 screen 1336，顶部 header/y760 等也上移；v21 无 probe、无诊断带，因此无法在屏上直接看出 base 偏移。v22 probe 命中则所有绘制改到 S；未命中时诊断带仍可在 screen12..290 看到 `RAW/PB/USE/PRB`，因此不会只看到 footer。

## 6. 本地静态/门禁验证（构建前）

- host gcc `-fsyntax-only -ffreestanding -fno-builtin -fno-stack-protector -fno-stack-check -mgeneral-regs-only -Wall -Wextra`（仅 host 语法/告警，非目标 arm64 编译）：`fairlady_early_screen.c` 通过。
- `patch --dry-run -p1 -d /tmp/v21src < 0004-fairlady-v22-early-vm-diag.patch`（v21 patched 树基线）通过；patch0004 新增 161 行，不改厂商 PE32。
- `python3 scripts/test-adt.py`：5/5 OK；`python3 scripts/test-upstream.py`：6/6 OK；`python3 tools/validate_fairlady_config.py`：11/11 PASS（保留 11 verified resources / 11 board pins）；`tomllib` 解析 board/porting 通过；PyYAML 解析 `.github/workflows/xnu.yml` 通过；`py_compile` 相关 Python 通过；payload builder `regenerate_adt` 实测 zero/半零 gate 通过（见 §3.1）。
- `.github/workflows/xnu.yml` 保留全部 fail-closed 门禁与字符串断言并新增：source-lock 阶段 patch4 存在及 24 个 v22 marker 字符串、early_c 阶段 V22/DIAG/BA/RAW FB/PRB/USE/functions 断言；Verify 阶段 board `dram_size==0 && adt.dram_base==0` 与 `owned_memory_size==0x130000000` 断言、v22 marker 24 项内核字节串循环、`q['checks']['fairlady_v22_early_vm_diag'] is True` 与 `v22_missing_markers == []` 断言。未手改 kernel.json 资格字段，`device_runtime_tested` 仍 false。

## 7. v22 CI 构建、产物与归档（构建后事实）

- fork `luuuzzzz/UniXNU-fairlady` 分支 `bringup/m0-build-chain`，提交 `d0d953ff9b020ea335f27ba6bd26ac0cb4dccb10`（`fairlady v22: zero ADT dram placeholder and add early VM diagnostics`）；手动 dispatch `xnu.yml`：run id `50510075088`、run_number **29**、job id `155852194419`，创建 `2026-12-19T16:17:56Z`，job `16:18:00Z`–`16:30:15Z`，结论 `success`。steps 1–14（含 step10 source-lock fail-closed、step11 Build XNU 12377.121.6 and the FAT payload、step12 Verify iOS 26.6.2 target resources/NativeUfs patches/payload contract、step13 panic entry、step14 Upload）及 post steps 26–29 全部 `success`，无失败日志需要归档。step12 原始输出：`iOS26 target verify: xnu=12377.121.6 Darwin=25.6.0 kernel=21155088 bytes, payload=188743680 bytes, loadable/runtime_qualified/instruction_relocation_complete true, NativeUfs and v21/v22 VM markers present, ADT dram-base/dram-size zero sentinel`。
- 归档目录 `gh-run-29/`（未提交）：`artifact.zip` 15,321,853 B sha256 `cd1d1e2c94e514d983de36c45242a4c75cac10b34e95e0b61cdebd17838faebf`（GitHub artifact id `17319450804`、name `fairlady-xnu-29`、digest 同）；`actions-run.log.zip` 423,475 B sha256 `046ab8af889ccdaf908be9761ee8c53d4db86f45fbc851a8f892e5cebd81b690`（原始日志包，未改写）；`jobs.json` 4,191 B sha256 `6ef16bd7faa42adfd189716c4b03b156bf96165a0ccdbea7c68297d84bfa2a74`；`run.json` 13,836 B sha256 `68fa789d2bbf0c40c88cde19e795debb498e4714ed13ecf79783d8ab8a7c0e0d`。解包位于 `gh-run-29/artifact/` 与 `gh-run-29/logs/`。
- `v22/kernel.macho`：**21,155,088 B**，sha256 `0c3b5dd051cc5579e144ee28bf94e078b69899d0f521839c1709700625c3a487`，thin arm64 `MH_EXECUTE`，25 条 load command，symtab 94,836 项（symoff 16,674,592 / stroff 18,191,968），`_mh_execute_header` VA `0xFFFFFFF007004000`；LC_UNIXTHREAD PC `0xFFFFFFF0075644A8`（VM_RVA `0x5604A8`），`_fairlady_early_entry` VA `0xFFFFFFF007567520` / RVA `0x563520`；`_fairlady_early_entry_c` RVA `0x554A3C`，证明 `extern const f_u8 _mh_execute_header[]` 与新增诊断符号已成功链接。`v22/kernel.json` 7,950 B sha256 `5f5cd0262c9930fe77db315394e62e4c390b8de37594a9e9106ec071ac23dfd2`：`device_runtime_tested=false`，`fairlady_v21_early_vm_markers=true`、`fairlady_v22_early_vm_diag=true`、`v21_missing_markers=[]`、`v22_missing_markers=[]`、`runtime_qualified=true`（未手改）。
- `v22/payload.json` 609 B sha256 `b083d30c18762809e279ef130477b454ae80feb1dbdeaf74999db8569d314b56`；`v22/unixnu.lock` 625 B sha256 `d0af551f1a9dcc900659cd175178c714ebbe243da03b94169cabef055a9e09a9`；`v22/fairlady-xnu12377-source.json` 1,969 B sha256 `7708568f1179ceb605ee41695f4f48f7dea891802360a90d4673ec383858c055`。CI 原始 180 MiB `payload.img` 188,743,680 B sha256 `fb9d3036547eff401349cd4b26f9587acd81b2643a7567424822c27cb779be76`（保留在 `gh-run-29/artifact/out/fairlady/payload/payload.img`）。
- 按 v11 固件契约用 `payload-root` 副本（`/tmp/pr22`）重打包：`v22/Mu-fairlady-payload-v22.img` **188,743,680 B** sha256 `a6be953a07fdc04da59207b9a5b5c0f75108cdbc5fed6df5c981de1a804707e8`，content_bytes 21,287,471，size_mib 180；`v22/v22-v11compat-manifest.json` 1,056 B sha256 `be721aad7189e4ecf4dceb34821e69b54bc859e0f1714f06bf31db43904a7b86`。清单内：`kernel.macho` 21,155,088 B sha256 同上；`kernel.macho.adt` 11,256 B sha256 `58dcc3f7cd8c0b458b40996cc4b551e0b766a48111a840474da44e9f13c81093`（`dram-base=0x0,dram-size=0x0`, `darwinboot-memory-size=0x130000000`, `cpu0`, GICv3 0x17000000/19.2 MHz）；`UniXNU.efi` 95,232 B sha256 `07b71ead…f1e28`、`DarwinBoot.efi` 25,600 B sha256 `86ae287e…b30a9`、`unixnu.toml` sha256 `f77e4ead…3ce`；kernel args `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic`；`hardware_tested=false`。
- v22 内部符号（VA 基址 `0xFFFFFFF007004000`；VM_RVA = VA−基址）：`_fairlady_early_set_dram` `0xFFFFFFF007556520`/`0x552520`；`_fairlady_early_screen_substage` `0xFFFFFFF007553924`/`0x54F924`；`_fairlady_early_screen_stage` `0xFFFFFFF007554564`/`0x550564`；`_fairlady_early_screen_stage_alias` `0xFFFFFFF007558918`/`0x554918`；`_fairlady_early_screen_stage_vm` `0xFFFFFFF0075588A0`/`0x5548A0`；`_fairlady_early_fb_pa` `0xFFFFFFF007558974`/`0x554974`；`_fairlady_early_set_vm_alias` `0xFFFFFFF007558888`/`0x554888`；`_fairlady_early_entry_c` `0xFFFFFFF007558A3C`/`0x554A3C`；`_fairlady_early_entry` `0xFFFFFFF007567520`/`0x563520`；`_arm_vm_init` `0xFFFFFFF00755B534`/`0x557534`；`_arm_vm_physmap_slide` `0xFFFFFFF00755D408`/`0x559408`；`_arm_vm_page_granular_prot` `0xFFFFFFF00755CC84`/`0x558C84`；`_arm_vm_page_granular_helper` `0xFFFFFFF00755CFC0`/`0x558FC0`；`_cmp_ptov_entries` `0xFFFFFFF00755D628`/`0x559628`；`_phystokv` `0xFFFFFFF00755A6E8`/`0x5566E8`；`_arm_vm_init.cold.17` `0xFFFFFFF007CC7CB0`/`0xCC3CB0`。诊断 globals：`_g_fb_base` `0xFFFFFFF00803FDA8`/`0x103BDA8`，`_g_draw_base` `0xFFFFFFF00803FDB0`，`_g_dram_base` `0xFFFFFFF00803FDB8`，`_g_dram_size` `0xFFFFFFF00803FDC0`，`_g_ba_raw_width/height/rowbytes/depth` `0xFFFFFFF00803FDD8/…FDDC/…FDE0/…FDE4`，`_g_ba_phys_base` `0xFFFFFFF00803FDF0`，`_g_ba_mem_size` `0xFFFFFFF00803FDF8`，`_g_ba_selected_pa` `0xFFFFFFF00803FE08`，`_g_ba_r0` `0xFFFFFFF00803FE10`，`_g_ba_recovered_pa/r0` `0xFFFFFFF00803FE20/…FE28`，`_g_probe_fb` `0xFFFFFFF00803FE30`，`_g_fb_use` `0xFFFFFFF00803FE38`，`_g_trace_colors` `0xFFFFFFF00803FE3C`。这些是构建产物静态记录；设备离线，未做 v22 实机推断。

## 8. porting.toml / board.toml / 文档更新与双端同步校验

- `board.toml`：`[payload] dram_size="0x0"`、`["payload"."adt"] dram_base="0x0"`（全零 sentinel），`owned_memory_size="0x130000000"` 保持，`cpu_regs="0"`、`defaults.u32.vmm-present=1`、`chosen.u32.kernel-ctrr-to-be-enabled=0` 不变；`[userdata]` 保持 `status="unresolved-live-gpt-permission-denied"`，无伪造 LBA/UUID。文件 10,691 B sha256 `3ba062ece32c56908c0ee108837b8e442a95f70454cbf31abaf5d07196211caf`。
- `porting.toml`：memory/display/diagnostics 三个 area 追加 v22 findings/limits/next_action/completion：记录 ADT zero sentinel 与 `/memory/reg`、`/cpus/cpu0 clock`、framebuffer claimed window 仍待真机只读核对；记录 boot_args/Video 布局匹配、`BAH=0` 门槛/恢复分支、probe 与 S4.31–S4.63/SUB marker、v21 S4.3→S4.4 停点静态 RVA；记录 run29 产物哈希、gate 结果、设备离线未实机及下一次 RAM-only 分流步骤。文件 918,009 B sha256 `271a71c56574a2912bff1d972e7633e9c2864c7188df45aabad4ac98dd764749`。
- 同步包：`v22_sync_20261219.tar.gz` 17,397,688 B sha256 `b5e42338c9b202ee428555a0f7c50782ceb92495ae05e77dddf97126e8a9a80e`，CDN `https://aka.doubaocdn.com/s/lQU8ffbLbv`，24 个文件。Windows 仓库 `C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady` 已解包，Windows 下载包实测 SHA-256 与 VM 一致。双端逐字节一致的关键文件（SHA-256 一致）：`porting.toml`、`board.toml`、本 v22 文档（§7/§8 回填后的最终版本，同步后校验）、`.github/workflows/xnu.yml` 98c663f5…1ada5、`tools/build-fairlady-xnu12377.sh` dc72c00b…b84cc、`tools/qualify-fairlady-xnu12377.py` 34a305ec…7c71、`tools/build-fairlady-payload.py` 3ac7ca59…1c24、`tools/validate_fairlady_config.py` 14221203…fdc、`scripts/make-fairlady-adt.py` 8ccf7cf5…c20e、`scripts/test-adt.py` c632785a…ce40、`scripts/test-upstream.py` e67cc357…176、`fairlady_early_screen.c` d95ed752…1f8、`0004-fairlady-v22-early-vm-diag.patch` 7852adaa…3b0e、`v21/IMG_0496.JPG` 0c78a4cd…d8ea、`v22/kernel.macho` 0c3b5dd0…a487（21,155,088 B）、`v22/kernel.json` 5f5cd026…dfd2、`v22/payload.json` b083d30c…4b56、`v22/unixnu.lock` d0af551f…09a9、`v22/fairlady-xnu12377-source.json` 7708568f…c055、`v22/Mu-fairlady-payload-v22.img` a6be953a…07e8（188,743,680 B）、`v22/v22-v11compat-manifest.json` be721aad…7b86、`gh-run-29/actions-run.log.zip` 046ab8af…b690、`gh-run-29/jobs.json` 6ef16bd7…2a74、`gh-run-29/run.json` 68fa789d…0e0d。
- VM 校验（Linux Python 3.12）：`tomllib` 解析 `board.toml`/`porting.toml` OK；PyYAML `safe_load` `.github/workflows/xnu.yml` OK；6 个脚本 `py_compile` OK；`tools/validate_fairlady_config.py` PASS 11/11（含 11 resources/board pins/iOS 26.6.2 target）；`scripts/test-adt.py` 5/5 OK；`scripts/test-upstream.py` 6/6 OK；`git diff --check` OK。`device_runtime_tested` 仍为 false；`board.toml` 零值与 `owned_memory_size` 在 CI step12 也有断言。
- Windows 校验（Windows Python 3.15.0，历史环境无 git.exe、无 PyYAML）：`tomllib` 解析 `board.toml`/`porting.toml` OK（读到 dram_size=0x0、dram_base=0x0、owned_memory_size=0x130000000、userdata unresolved）；6 个脚本 `py_compile` OK；`tools/validate_fairlady_config.py` PASS 11/11；`scripts/test-adt.py` 5/5 OK。`scripts/test-upstream.py` 为 5 pass + 1 error：唯一错误 `test_patch_isolation_reuse_and_failure` 调 `git init -q` 时 Windows 无反病毒/环境内的 `git` 可执行文件（`where git` 退出码 1，`FileNotFoundError [WinError 2]`）；这是既有 Windows 环境缺少 git 的测试前置限制，不是脚本/配置回归，完整 traceback 保留在本轮工具输出；上游/补丁校验以 VM 6/6 OK 和 CI step10 source-lock 为准。YAML 未在 Windows 重解析（无 PyYAML），以文件 SHA-256 与 VM 一致证明同字节，PyYAML 解析结果由 VM 提供。
- 本轮未执行任何实机、`fastboot`、`adb` 或 UFS/GPT 操作；只做静态/构建/打包/文档/同步。设备离线，不推断 v22 实机结果，不推断苹果标、桌面、挂根。

## 9. 结论边界与下一次实机只读/诊断矩阵（设备离线，不推断）

- v22 仅把以下问题变成可屏显验证：(a) v21 `BAH=0` 是 x0 门槛拒绝、恢复 args 后的 raw 值、还是 raw 真为 0（看 `BA/R0/KB/A2/AR0/RAW FB/W/H/R/D/PRB/PB/MS/USE/SEL`）；(b) 实际 scanout base 是否与推断 `0xFC7C0000` 一致（`FB/PRB/USE`）；(c) `/chosen` 占位清零后 DarwinBoot 是否回写（`DRAM B/S` 与 `RAW PB/MS`）；(d) S4.3 后停在哪一细 marker（footer trace + stage 文本 + `SUB` 计数）。
- 下一次实机仍必须：只使用 v11 `Mu-fairlady.img`（3,309,568 B sha256 `91974f65…c494`）`fastboot boot` → 等 `fairlady-uefi` → `fastboot stage` v22 payload → `oem ramdisk`，仅 RAM-only，必要次数一次，录屏/拍照归档；不 flash/erase/写 UFS/GPT、不重分区、不持久化 set_active；设备不连接就不做结果推断。即使看到 probe/FB 正确或后续 marker，也不推断苹果标、桌面、挂根；`device_runtime_tested` 保持 false，直到实机证据按门禁回填。
- 若停在 S4.3：先看诊断带 `USE` 与 `PRB/RAW FB` 区分 probe 未命中/错位；若 probe 命中且所有行都可见但仍无 S4.31，说明异常在 S4.3 调用返回到 S4.31 之前（内联代码）；若见 S4.31/4.32 后停，指向第一次 `arm_vm_physmap_slide`；S4.44–4.48 与 SUB 451–454 指向 granular helper/PTE 循环；S4.61–4.63 指向 slide；S4.35 后停指向 `ptov_range` 断言；S4.4 出现后停指向 alias/后续 MMU 切换。仅按屏显事实记录，不把候选当已证实根因。