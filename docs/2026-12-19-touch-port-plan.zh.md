# fairlady synaptics-s3910 触控移植静态准备（不实机、不推断）

日期：2026-12-19；状态：**仅静态审计与移植计划**。设备未连接，未编译/加载/实机验证触控；不写 UFS、不改厂商 PE32。保留已移植的 NativeUfs 三个板级补丁与 SMMU 测试通过结果。

## 1. 本 fork 现状

- `resources/fairlady-display-touch-config.json` 的 touch 段：variant `synaptics-s3910`，compatible `synaptics-tcm`，DT node `/soc/synaptics@0`，分辨率 1216×2640，attached_bus phandle `0x74f`，vddi supply phandle `0x43f`（1.8 V ×2），interrupt-parent `0x30`，interrupts `0x9e / 0x2008`（IRQ pin 0x9e flags 0x2008），pinctrl phandles `0x74a/0x74b/0x74c/0x74d/0x74e`（default / ts_reset_active / ts_reset_idle / ts_avdd_on / ts_avdd_off），cs_active 0，create_with_power_on_support=true。参数来源为 PLZ110 OTA DTB/board 记录；不是驱动实现。
- 本 fork 只有缓存中的通用 `drivers/NativeGeniSpi/{GeniSpi.c,GeniSpi.h}`，**没有** `FairladyTouch.cpp`、`TouchPlatform.h`、`TouchStart.cpp`、`S3910.{c,h}`、`SpmiV8.h`、`OriginalHidDeviceABI.h`、`RpmhGuard` 的 C 实现，也没有 `native_owner_data_stage` / `fairlady_keys_stage` 所属的 owner-data/keys 栈。
- `xnu12377/files/bsd/dev/fairlady/SmmuTakeover.h` 提供 `UfsSmmuPlan`、`planUfsSmmu`、`configureUfsSmmu`（hash `fd13c005…c84`），与参考 `UniXNU-infiniti` 的 `upstream/SmmuTakeover.h`（hash `b98f812a…50`）**不是同一份文件**；不能直接认为参考触摸驱动可编译到当前树。
- `NativeUfs.cpp` 保留 power-on、SMMU window `0xd0000→0x100000`、HIBERN8 exit 三补丁；SMMU host test 通过记录保留。本轮未改 NativeUfs。

## 2. 参考实现静态审计（来源与文件）

来源：公开 `waliur29/UniXNU-infiniti`，参考 commit `886796ba839fccd86312973ff84b1681b735ac65` 的 `patches/run160/`（通过 raw 读取到 `/tmp/touchref`，仅作静态参考，未复制入构建）：

| 文件 | 大小 (B) | 说明 |
|---|---:|---|
| `FairladyTouch.cpp` | 20,599 | 平台粘合层：硬编码 MMIO 映射/SMMU/DMA/GPIO/RPMH/SPMI，创建 `IOHIDDevice`（Product `Fairlady S3910`）并接 `IOHIDEventDriver` |
| `TouchPlatform.h` | 10,202 | GCC 时钟、SPMI PMIC VDDI/AVDD、GPIO pin 配置函数（硬编码寄存器偏移/值） |
| `TouchStart.cpp` | 3,909 | 启动门：boot-arg `fairlady-touch=1`，等待 owner-data/keys 阶段，创建内核线程挂载驱动 |
| `S3910.c` / `S3910.h` | 12,510 / 1,414 | Synaptics S3910 协议状态机（10 触点、512 B payload、`s3910_start/poll/decode/hid_report`） |
| `GeniSpi.c` / `GeniSpi.h` | 15,536 / 9,152 | GENI SPI 引擎（DMA/FIFO、9.6 MHz 配置、clock 19.2 MHz 源） |
| `RpmhGuard.h` | 453 | 只声明 `fairlady_rpmh_acquire/release`，对应的 C 实现不在该路径 |
| `Reports.h` | 1,692 | HID 触摸描述符（10 指）与边缘处理辅助；注释称 HID layout 来自 UniXNU/NativeHidInput（BSD-2-Clause-Patent） |
| `upstream/SmmuTakeover.h` | 5,784 | infiniti 版 SMMU 实现；与本地 fairlady 版 hash/接口不同 |

**取不到/缺失的文件**（该 commit 对应 raw 路径返回 404）：`OriginalHidDeviceABI.h`、`SpmiV8.h`、`S3710.h`。其中前两个是 `FairladyTouch.cpp`/`TouchPlatform.h` 的直接 include，必须从其他上游路径/版本补齐或提供 fairlady 本地替代接口；不能静默删除依赖。

### 2.1 参考启动门与依赖

- `TouchStart.cpp`：`PE_parse_boot_argn("fairlady-touch", ...)` 只有值 `1` 才启用；要求 `native_owner_data_stage == 4` 且 `native_owner_data_status == 0`，并要求 `fairlady_keys_stage == 5`；否则停在 `wait-data`/`wait-keys` 状态；满足后 `kernel_thread_start` 调 `IOService::getResourceService()`，通过 `OSMetaClass::preModLoad(g_kernel_kmod_info.name)` / `postModLoad` 调 `__GLOBAL__sub_I_FairladyTouch.cpp`，再创建/attach/start `FairladyTouch`。
- 当前 fork **没有这两个阶段变量/owner-data/keys 栈**，且 `fairlady-touch` 未默认开启。后续若直接启用参考 `TouchStart` 会永远停在 `wait-data`；必须先决定是移植最小 owner-data/keys 就绪门，还是在 fairlady 诊断根中用独立可审计的探测门（不能假装阶段已满足）。

### 2.2 参考实现硬编码的硬件假设（全部需 fairlady 真机/DTB 核对）

`FairladyTouch.cpp`/`TouchPlatform.h` **没有解析 fairlady DT 的 `attached_bus`/`vddi`/`interrupt-parent`/`pinctrl` 属性**，而是硬编码参考板（infiniti/Pagani 路线）的物理地址和 GPIO 编号：

- SMMU：`0x15000000` 映射 1 MiB；为触摸 DMA 申请 stream `0x523` 的 8192 B 上下文；若该 stream 已被占用则返回 `-16`；同时写 SMMU 全局寄存器 `0x70/0x74`。这与本地 NativeUfs 的 stream `0x60` 使用相同 SMMU 基址，必须先确认 SMMU 上下文 bank 不冲突、且 `planUfsSmmu` 的 API 一致。
- 供电/SPMI：database `0x81c60000`（0x20000）、RSC `0x18920000`（0x10000）、core `0x0c400000`（0x3000）、mapping `0x0c403000`（0x8000）、owner `0x0c42a000`（0x8000）、observer `0x0c4c0000`（0x400000）、writer `0x0c900000`（0x400000）；VDDI 扫描值 `0x0c0330db`、AVDD 通道 `0x390`，以及 `TouchPlatform.h` 中 `0x52018`、`0x23548..`、`0xa9004..` 等 GCC/PMIC 寄存器序列。
- 时钟/GENI：GCC `0x00100000`（0xb0000），GENI serial `0x01a80000`（0x4000），wrapper `0x01ac0000`（0x2000）；`geni_spi_set_clock(..., 9600000, 19200000, select)`。
- GPIO：TLMM `0x0f100000 + pin * 0x1000`，pin 编号硬编码 `{48, 49, 50, 51, 159, 158}`；索引 4 作为 reset 控制（GPIO 方向/复位时序），pins[5] 轮询状态；`fairlady_touch_pin(index, saved)` 中 `0x3ff` 掩码与 `0x800` 等位定义是参考板 pinctrl 配置，**不能直接冒充 fairlady DT 的 pinctrl 0x74a–0x74e**。
- 中断：参考代码在 `bindEvents()` 里找 `IOHIDEventDriver`（`metaCast`）并读取 `PrimaryUsagePage`/`PrimaryUsage`/`Built-In`/`DisplayIntegrated`/`Digitizer`；未看到 fairlady DT 中断号 `0x9e`/flags `0x2008` 的解析或 IRQ 注册接线；轮询 timer 作为备用。需要后续确认 fairlady SPI/GPIO IRQ 路由与 `interrupts` 属性实际由哪个驱动消费。
- 编译依赖：`IOHIDDevice`、`IODeviceMemory`、`IOBufferMemoryDescriptor`、`IOCatalogue`、`IOWorkLoop`、`IOTimerEventSource`、`OSMetaClass`、`kernel_thread_start` 等；需要确认 annibale xnu12377 树中这些符号/头文件可用，并纳入 `xnu.yml` 的源 patch/build 门禁，而不是仅在 VM 上放源码。

## 3. fairlady 移植方案（分阶段、每步可回滚、未实机不声称成功）

### 阶段 T0：静态资产与配置冻结（本轮完成）

- 保留 `resources/fairlady-display-touch-config.json` 的 fairlady DT 参数作为唯一配置事实来源；将参考驱动登记为“参考实现、未移植、硬编码地址待核对”，不加入 `CONFIG_XNU_*` 假开关，不改 `board.toml` 默认 boot-args。
- 记录来源 commit/hash 和缺失文件，确保可复现取回：`FairladyTouch.cpp` sha256 见本轮归档，`S3910.c/h`、`GeniSpi.c/h`、`TouchPlatform.h`、`TouchStart.cpp`、`RpmhGuard.h`、`Reports.h` 同上；在后续正式移植 commit 中保存到明确目录并加 license/provenance 清单。

### 阶段 T1：补齐纯算法层（不触 MMIO，可主机测试）

1. 取齐/实现缺失的 `SpmiV8.h`、`OriginalHidDeviceABI.h`，确认 `RpmhGuard` 的 `fairlady_rpmh_acquire/release` 实现来源；若上游不可得，按 fairlady 可用接口写最小 shim，并在文件中标注来源/许可。
2. 将 `S3910.c/h`、`GeniSpi.c/h` 放入 `xnu12377/files/` 的明确子目录，先做主机侧 unit test：`s3910_decode` 输入已知 HID/I2C 报文（可从参考测试或协议构造）验证坐标/触点/flags；`geni_spi` 的寄存器状态机用 mock read/write 做单测。门禁加入 `xnu.yml` 的 host test；不通过不得进入内核构建。
3. 核对 `S3910.h` 的 10 触点/512 B 缓冲区与 `Reports.h` 10 指描述符匹配，明确 1216×2640 坐标缩放/翻转（参考代码 `s3910_decode(..., uint16_t, uint16_t, ...)` 需核对传入的 max_x/max_y 是否在 `FairladyTouch` 用 1216/2640）。

### 阶段 T2：从 fairlady DTB/资源核对硬件绑定

1. 用只读来源（已保存的 PLZ110 DTB / 设备回 Flyme 12.7 后只读 `dtc -I dtb -O dts` 或 `/proc/device-tree`）解析 `synaptics@0`：
   - `attached_bus = 0x74f` 指向的 SPI 控制器节点、`reg`/`spi-max-frequency`/`cs`；
   - `vddi-supply = 0x43f` 指向的 PMIC/RPMH 资源与 regulator 节点；
   - `interrupt-parent = 0x30` + `interrupts = 0x9e 0x2008` 的 GIC/GPIO 路由；
   - `pinctrl-0..` 五个 phandle 对应的 TLMM pin 编号、function、drive-strength、reset/avdd 时序。
2. 与参考硬编码值逐项对照：`0x01a80000/0x01ac0000`（GENI）、`0x00100000`（GCC）、`0x0f100000`（TLMM）、`0x0c400000/0x0c403000`（SPMI）、`0x81c60000/0x18920000`（RPMH）、SMMU `0x15000000`、GPIO `{48,49,50,51,159,158}`、stream `0x523`。**不匹配时以 fairlady DTB 为准重写参数表，绝不沿用参考板数值并推断可工作**。
3. 确认触控中断应通过 GIC SPI/扩展 GPIO 还是轮询 timer；参考 `0x9e` 是否对应 fairlady 的 Linux/DT 中断号需核对 `interrupt-parent` 节点与 GIC 偏移。

### 阶段 T3：内核驱动集成（仍需编译门禁，未实机不启用）

1. 在 `xnu12377/files/` 加入 fairlady 适配层（可由参考 `FairladyTouch.cpp`/`TouchPlatform.h` 改写，但硬件地址全部参数化/由 fairlady 配置提供），提供 `fairlady_touch_start()` 与 `fairlady_touch_progress_line()`；在 `bsd/conf/files` 与 fairlady 构建脚本接入，新增 `qualify` 静态检查（符号、marker、无未解析符号），不通过 `xnu.yml` Verify 不产出。
2. 启动门：保留 `fairlady-touch=1` 显式 opt-in（默认不启用，避免在显示/挂根未通时引入新的 panic 变量）。若移除 `native_owner_data_stage==4`/`fairlady_keys_stage==5` 硬依赖，必须写清诊断分支仅用于“触控隔离验证”，不能伪装为完整用户态；若保留依赖，先移植最小 owner-data/keys 状态源并在 boot progress 中打印状态。
3. SMMU 复用：仅使用本地 fairlady `SmmuTakeover.h` 核验通过的 `planUfsSmmu/configureUfsSmmu` 路径（或为其增加明确的触摸专用参数/冲突检测），确认与 NativeUfs stream `0x60` 的 bank/slot 不冲突；SMMU 擦写前必须有回读校验，禁止写 UFS 分区。
4. 供电/时钟/复位：按 T2 核对的 fairlady 参数实现，先在 `fairlady-touch=1` 下做“只读 ID/版本探测”阶段（不启用输入上报），记录 IOReturn、vendor/product、`s3910` version/command、IRQ count；失败只记录一次，不循环重试。

### 阶段 T4：HID 事件与实机验证（设备可用且获得同意后）

1. 接入 `IOHIDDevice`/`IOHIDEventDriver` 绑定与 10 指描述符，确认坐标 0..1216/0..2640 映射到屏幕旋转方向；由用户手动触摸记录 `fairlady_touch_reports/frames/contacts/last_x/last_y` 和一次单指/多指轨迹。
2. 实机脚本只使用 `fastboot boot/stage/oem ramdisk` 和只读日志/截图/人工触摸；不写 UFS、不 flash/erase。任何失败按原样归档（`oem log`、照片、寄存器、phase）并停止，不推断触控通过。
3. 更新 `porting.toml` input/touch 区：把 T0→T4 状态改为有证据的 `pending`/`blocked`/`verified`；未实机前保持“准备中、未验证”。

## 4. 当前边界（不可越过）

- 不复制参考板的硬编码 MMIO/GCC/PMIC 地址冒充 fairlady 已验证硬件事实；对 fairlady 只用 `resources/fairlady-display-touch-config.json` 的参数作为待绑定输入。
- 不添加 fake `CONFIG_XNU_NATIVE_LEGACY_DISPLAY` 或未经核验的触控 Kconfig；不修改厂商 PE32；不写内置存储。
- 本轮不编译 `FairladyTouch.cpp` 进入内核，不改 `xnu.yml` 构建产物；`v19` 的触控仍为“未移植/未验证”。