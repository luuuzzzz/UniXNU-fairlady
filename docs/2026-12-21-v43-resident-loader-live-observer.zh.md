# 2026-12-21 v43：Ace5 风格常驻 loader（CPU0 USB） + XNU CPU4 live mailbox 观察

## 结论与当前状态

- v43 按用户确认的“完整 Ace5 loader 常驻观察”路线实现：**CPU0 留在 UEFI/BDS 持续应答 USB fastboot**（`oem live-log` / `oem log` / `oem screenshot` / `get_staged` / `oem reboot`），**CPU4（MPIDR `0x400`）通过 PSCI `CPU_ON` 运行 XNU**；XNU 通过 `/chosen` command line 的 `fairlady-live=0x...` 与共享 4 KiB mailbox 写回阶段、fault、panic 状态。
- XNU 在 `arm_vm_init` 建立 mailbox 高 VA alias（`VM_MIN_KERNEL_ADDRESS + 16 * ARM_TT_L2_SIZE` = `0xFFFFFFE002000000`），并通过 patch 0013 调用 `fairlady_early_set_live_alias()`；panic 时在 mailbox 写入 `owner=PANIC`/`panic_reason`/stage ring 并显示 `LIVE OBSERVER WAIT REBOOT`，不再 30 秒自复位；若 live mailbox 不可用则保留 v42 的 30s PSCI `SYSTEM_RESET` fallback。
- 固件常驻 loader、XNU live mailbox、patch 0013、ADT `cpu_regs=0x400`、payload/verify 校验与 `xnu.yml` 门禁已完成并推送（commit `ccfdc22`）。
- 全程约束不变：RAM-only，`fastboot boot v43/Mu-fairlady-v43.img` → `stage v43 payload` → `oem ramdisk`；不 flash/erase、不写 UFS/GPT/userdata/NVRAM、不持久化 `set_active`、不改 xbl/abl/厂商 PE32、不手改 `kernel.json`。

## v43 代码实现

### 1. 共享 live mailbox ABI

- 新文件 `FairladyLive.h`（UEFI）与 `xnu12377/files/osfmk/console/fairlady_live.h`（XNU）完全一致：
  - magic `0x56494C46`，version `1`，`sizeof(FAIRLADY_LIVE_MAILBOX)=0x1000`；
  - `owner`：`LOADER=0`、`RUNNING=1`、`PANIC=2`；
  - 64 条 stage log ring（每项 `0x30` B），并在固定字段记录 `stage` / `last_label` / `stage_label` / `substage` / `panic_reason` / ESR / FAR / ELR / SPSR / fault counters / heartbeat / `time_cntpct`；
  - `LastReport` 由 CPU0 loader 通过 `get_staged` 取回。

### 2. UEFI 常驻 loader（CPU0）

- 新增 `FairladyResident.h/.Asm/.Boot.c`：
  - `FairladyResidentAsm.S` 提供 4 KiB 位置无关 trampoline（entry `0x0`、fault mark `0x50`、fault `0x58`、vector `0x800`、end `0x1000`），恢复 `CPACR_EL1`/`SCTLR_EL1`（清 M/C/I）、设置 VBAR 后跳 XNU entry；同时导出 cache clean/invalidate、`PsciCpuOn(0xC4000003)`、`PsciSystemReset(0x84000009)`。
  - `FairladyResidentBoot.c` 在 UEFI kernel owned window 内、TrustCache 之后且低于 `TopOfKernelData` 预留 `LivePage`、2 页 `TrampPage`、`StartInfoPage`，避免被 XNU pmap 重新分配覆盖；`FAIRLADY_RESIDENT_START_INFO` 增加 `StartInfoPa`，PSCI `CPU_ON` 的 context id 指向 `StartInfoPage`，trampoline 从该页读取 `EntryPa/BootArgsPa/Cpacr/Sctlr` 后以 `x0=BootArgsPa` 跳转。
  - loader 向 boot_args `CommandLine` 追加 ` fairlady-live=0x<LivePage>`；`PSCI CPU_ON` 前打印启动信息，避免成功跳转后覆盖 XNU 屏幕。
- `FairladyFastboot.c/.h` 增加常驻模式：支持 `oem live-log` / `oem log` / `oem screenshot` / `oem reboot` / `reboot` / `continue`；`FairladyFastbootResidentLoop()` 手动泵 `FbPoll()`，24 秒后关闭 CPU0 `ICC_IGRPEN1_EL1`/`ICC_IGRPEN0_EL1` 并 `daifset #0xf`，之后继续手轮询 USB。
- `FairladyDeviceBootManager.c` 在 `oem ramdisk` 后调用 `FairladyResidentPrepare/Run`；失败时保留常驻观察与 `oem log/reboot` 诊断能力。

### 3. XNU live mailbox 与 patch 0013

- `fairlady_early_screen.c` 新增 freestanding live 辅助函数：解析 `fairlady-live=0x...`、校验 mailbox magic/version/size、写 stage ring、fault/panic 状态；在 `arm_vm_init` 确定最终 `g_ba_selected_pa` 后进入 `fairlady_live_init()`。
- `xnu12377/patches/0013-fairlady-v43-live-observer.patch`（仅 `osfmk/arm64/arm_vm_init.c` 增量）：
  - 新增 `fairlady_early_map_live_final()`：在 `VM_MIN_KERNEL_ADDRESS + 16 * ARM_TT_L2_SIZE`（32 MiB）为 mailbox 单页建立 L3 页表并映射为 Normal-WB、outer-shareable、EL1 RW、PXN/UXN；
  - 在 FB alias 后映射 live alias 并打 `S4.39 LIVE_ALIAS_MAP`，在 `ml_enable_monitor()` / `fairlady_early_set_vm_alias()` 后调用 `fairlady_early_set_live_alias(fairlady_live_kva)` 并打 `S4.42 LIVE_ALIAS_SET`。
- panic 时 `fairlady_live_write_panic()` 写 `owner=PANIC`、panic reason 与 log，进入 `LIVE OBSERVER WAIT REBOOT` 等待 CPU0 的 `oem reboot`；无 live mailbox 时走 v42 的 30s self-reset fallback。

### 4. ADT / 构建 / 离线校验

- `scripts/make-fairlady-adt.py` 支持 `cpu_regs` 并按 little-endian u32 写入 `/cpus/cpu0/reg`；`board.toml [payload.adt] cpu_regs = "0x400"`（CPU4 MPIDR）。`scripts/test-adt.py` 6 tests OK。
- `tools/build-fairlady-xnu12377.sh` 覆盖/幂等应用 v43 文件与 patch 0013；`.github/workflows/xnu.yml` 增加 v43 patch/源码/ABI/ADT/kernel markers 门禁。
- `tools/build-fairlady-payload.py` 与 `tools/verify-v38-final-payload.py` 增加 `/cpus/cpu0/reg == board cpu_regs` 断言；`py_compile`、`validate_fairlady_config.py` PASS。
- 本地 Mu-Silicium 多次重编译成功（`build_uefi.py -d fairlady -r DEBUG`，最终构建结束 `13:26:57`，`EXIT=0`）；本地固件：
  - `SILICIUM_UEFI.fd` 3,145,728 B SHA-256 `9180f3a3aa54cac5c9ab55a0f00c8e6df0d489afb873831cd9f522f30552c154`
  - `SILICIUM_UEFI.fd-bootshim.gz` 1,490,528 B SHA-256 `b364d1dc977e9837e586ed8054bf17c0eebe218b9c384f5c5bf9916d4015d297`
  - 打包 `v43/Mu-fairlady-v43.img` 3,313,664 B SHA-256 `4f884ad43685c4833d9eace5d98163392c67a3e90d8ca5d763403f23e32e1dae`（v4 boot header，ramdisk_size=5 dummy）。
- firmware Actions run `50735506342` / run37 在 “Install the EDK2 toolchain” 因 runner apt 镜像返回大量 404（`gcc-13-cross`/`binutils-aarch64` 等）失败，与 v43 源码无关；本地构建与打包作为 v43 固件输入。

## v43 XNU CI 构建

- 触发 fork `xnu.yml` run `50735521665`（run #60，head `ccfdc2254584fd1517eed22177d617e8405c5642`），job `156558831049` 于 `2026-12-21T05:44:55Z` 成功（`Build XNU 12377.121.6 and the FAT payload`、`Verify iOS 26.6.2 target resources, NativeUfs patches and payload contract`、`Check the native panic argument path`、`Upload the kernel, payload and logs` 均通过）。
- 日志 `/home/user/build/unixnu-fairlady/v43/xnu-job-156558831049.log`（16,973 行）：v43 门禁检查通过，`PASS: real XNU panic/with_options/with_data wrappers...`、`PASS: v41 retarget...`、`PASS: v40 lower-bank...`；kernel 中确认包含 `FAIRLADY XNU V43 LIVE_OBSERVER MAILBOX`、`EARLY DIAGNOSTIC V43 LIVE_OBSERVER`、`EARLY DIAGNOSTIC V43 PANIC WAIT REBOOT`、`V43 LIVE OBSERVER`、`S0 LIVE_INIT`、`S4.39 LIVE_ALIAS_MAP`、`S4.42 LIVE_ALIAS_SET`。
- CI artifact `fairlady-xnu-60`（id `17411032366`，235,847,893 B zip，SHA-256 `3349c5c973ed8a64300886b609939e5bde633f7456712f9743ccf3388d3e80d9`）已下载解压；CI staging payload ADT 日志：`fairlady ADT: 11500 bytes, cpu0 reg=0x400, GICv3 /arm-io/gic (0x17000000), 19200000 Hz`。
- v43 kernel: `v43/kernel/kernel.macho` 138,681,352 B SHA-256 `a0f2c7b9b2c6a15240773255af03bafe6fa06915fe708707863ebd1b3bfb4868`；`v43/kernel/kernel.json` SHA-256 `e0f3b030203c41fd694a0ad55831a5ed5864efb1b8e894d19fda19424723b67c`。

## v43 payload 与离线校验

- 最终 payload 按 v42 同参数组装：`python3 tools/build-fairlady-payload.py --kernel v43/kernel/kernel.macho --payload-root v43/payload-root --output v43/Mu-fairlady-payload-v43.img --size-mib 180 --manifest v43/payload-v43.json --ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr --trust-cache v33/fairlady-trustcache.bundle`，日志 `v43/build-payload-v43.log`。
- 生成结果：`v43/Mu-fairlady-payload-v43.img` 188,743,680 B，SHA-256 `f3614d298b13b7c63dc8a6b49402d083975833c83d7ddb2ebf6a3cbb0a6d96b7`；manifest `v43/payload-v43.json` SHA-256 `a6517143ab9e4d4a84fc1024c9bbd58fac183a3f5409f3556c43d4d6055a24c2`。
- payload 内 ADT 为 11,604 B，SHA-256 `a389438a74d70fd441df7e17ccbb0a8944368dd758fc0cd13916bdf20f4b1328`，`/cpus/cpu0/reg = 0x400`；trustcache 89,080 B SHA-256 `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`；Data seed 1,085,568 B SHA-256 `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`；kernel args 保持不变。
- 离线校验 `tools/verify-v38-final-payload.py` PASS（`verified: true`，`v43/verify-v43.log`）：FAT16 内容、SHA256SUMS、ADT cpu0/reg、trustcache sidecar 与 owner-policy 固定值全部通过；7 个文件哈希写入 manifest。
- `v43/run-v43.ps1` payload SHA 已替换为 `f3614d...96b7`，并在 `oem ramdisk` 后增加 2 秒稳定等待避免 BDS resident prepare 阶段与首个 fastboot 命令竞争；Windows 侧 `Parser::ParseFile` 返回 `PARSER OK`。

## v43 实机运行

- 2026-12-21 13:38（Windows LULUZ）：`adb -P 5037 devices -l` 曾枚举到 `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1 transport_id:1`；`fastboot devices` 为空。
- 2026-12-21 13:54–13:56：再次检查时 `adb devices` 为空、`fastboot devices` 为空，`Get-PnpDevice` 未见任何 `USB\VID_22D9*` / WPD / ADB 节点（USB 总线仅见集线器和其它外设）。设备在主机侧已不在线，v43 RAM-only 实机流程尚未启动；需重新连接/唤醒手机后执行 `v43/run-v43.ps1`。

## 双端同步与归档

- VM 侧已同步到 Windows 仓库 `C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady\v43\`：
  - `Mu-fairlady-v43.img` 3,313,664 B SHA-256 `4f884ad43685c4833d9eace5d98163392c67a3e90d8ca5d763403f23e32e1dae`
  - `Mu-fairlady-payload-v43.img` 188,743,680 B SHA-256 `f3614d298b13b7c63dc8a6b49402d083975833c83d7ddb2ebf6a3cbb0a6d96b7`
  - `run-v43.ps1` 10,512 B SHA-256 `adc625135570439ac8010b0ed1e2e907f7b82af63ef374e913ae5711b1286f48`
  - `payload-v43.json`、`verify-v43.log`；Windows `Parser::ParseFile` 检查 `PARSER OK`。
- 共享临时 CDN：firmware `https://aka.doubaocdn.com/s/LfGhnAF5lq`、payload `https://aka.doubaocdn.com/s/wDIE8xNfcM`、run 脚本 `https://aka.doubaocdn.com/s/mr4yEkUoF2`、manifest `https://aka.doubaocdn.com/s/3BaTwskfcp`、verify 日志 `https://aka.doubaocdn.com/s/AMkGyjHS6J`。

## 风险边界与下一步

- 当前下一步仅剩 v43 RAM-only 实机：手机重新在 Windows 主机枚举（ADB 或 bootloader fastboot）后，运行 `v43\run-v43.ps1`，由 CPU0 常驻 loader 应答 `oem live-log`/`oem screenshot`/`get_staged`/`oem reboot`，记录 120 秒观察窗口与远程重启证据。
- 若 CPU4 MPIDR `0x400` 在 SM8850 fairlady 上未被 `PSCI CPU_ON` 接受，`oem live-log`/屏幕会保留 loader 状态；后续按实机证据调整 ADT `cpu_regs`（候选 CPU5 `0x500` 或 prime `0x10000`），不改 UB 持久分区。
