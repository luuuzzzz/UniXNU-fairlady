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

## v43 实机运行（2026-12-21 15:45:33–15:47:06，Windows LULUZ）

- 设备重新连接后，单次 RAM-only 执行 `v43/run-v43.ps1`：`adb reboot bootloader` 后 8.7s 见 bootloader，`fastboot boot v43/Mu-fairlady-v43.img` OK，27.1s 见 `fairlady-uefi`；`fastboot stage` 184320 KB OK（5.36s），`oem ramdisk` OK（0.035s）。
- CPU0 常驻 loader 成功应答 USB fastboot：2.01s 首次 `oem live-log` 成功，到 32.4s 共采到 59 份 `v43_live_log_*.txt`（1511–1512 B）与 6 张 `v43_screen_*.bmp`（2.0/7.2/12.4/17.6/22.8/28.0s，9,630,774 B）；首张 2.0s 截屏已显示 XNU 苹果标/进度条和 `PANIC CONFIRMED`，后续稳定显示 `STG=S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING`、`ESR=0x0000000096000046 ELR=0xFFFFFFF00E57D91C FAR=0xFFFFFFF6A2B7C000 SPSR=0x40400204`、`REASON UFS ROOT FAILURE: HIB UIC_RC HCS=00000010F IS=00000004 A2=00000001 STAGE=HIBERN`、`AUTO RESET 30S PSCI`。这同时证明 CPU4（MPIDR `0x400`）成功被 `PSCI CPU_ON` 拉起并运行到 XNU panic。
- 但 59 份 live-log 始终为 `owner=0 heartbeat=0 stage=0 stage_count=0 panic=0 fault=0 banner=0`、stage ring 为空；屏幕没有 `LIVE OBSERVER WAIT REBOOT`，XNU 走 v42 的 30s PSCI 回退，在 `oem ramdisk` 后 44.40s 主机重新看到 Android ADB（`3B164G01TZH00000 ... transport_id=2`），脚本记录 `rebootSent=False resetSeen=True resetAt=44.4029958 captures=65`。因此 v43 已验证 CPU0 常驻 loader/USB 命令通道，但 XNU live mailbox 未激活，远程 `oem reboot` 尚未触发。
- 原始证据已归档 `v43/evidence-v43/`：`evidence-v43-runtime.zip`（576,481 B，SHA-256 `47f24d628cb9dbbacaf8a793a2269959c6d363e3adcfe9dc8ec28ddbd4696b80`，CDN `https://aka.doubaocdn.com/s/p8YvNsUyxG`）、`fastboot_v43.log`、59 份 live-log、6 份 BMP + 2 份 JPG、`runtime_result.json`；`v43/run.json` 记录 `device_runtime_tested=true`、`live_mailbox_active=false`、`remote_reboot_verified=false`。

### 根因（已静态确认）

- loader 日志中的实际 command line 为 `... fairlady-live=0x8C9B2C000`；而 XNU `fairlady_live_init()` 在匹配 `fairlady-live=` 后只接受连续十六进制字符 `[0-9a-fA-F]`，遇到 `0x` 中的 `x` 立即 break，得到 `digits=1`、`parsed=0`，随后被 `(digits==0 || (parsed&0xFFF)!=0 || parsed<0x100000)` 判定失败并提前 `return`。因此 `g_live_pa/g_live_active` 保持 0，mailbox 从未初始化/写入，`fairlady_live_ptr()` 在 panic 时为 NULL，只能走 `AUTO RESET 30S PSCI`；这与 59 份 `owner=0` live-log、无 `LIVE OBSERVER WAIT REBOOT` 屏显以及 30s 后自动复位完全一致。

### v43b 最小修复（已构建并静态校验，待实机）

- 仅修改 UEFI 一行格式串：`FairladyResidentBoot.c` 中 `" fairlady-live=0x%lx"` → `" fairlady-live=%lx"`，使 loader 向 `/chosen` command line 追加纯十六进制地址 `fairlady-live=8C9B2C000`，直接匹配 XNU 现有解析器；XNU 内核与 payload 未改动，继续复用 v43 内核/payload（`a0f2c7b9...b4868` / `f3614d...96b7`）。
- 本地重新运行 `build_uefi.py -d fairlady -r DEBUG` 成功（15:55，Success），生成 `v43b/Mu-fairlady-v43b.img` 3,313,664 B SHA-256 `f0f16937b71d4acf62947e755202468645bc6d53ee2573cef74ba7556349d0aa`；静态检查确认 `BdsDxe.efi` 中旧串 `fairlady-live=0x%lx` 已消失、新串 `fairlady-live=%lx` 存在，`v43b/Mu-fairlady-payload-v43b.img` 与 v43 逐字节一致，`v43b/verify-v43b.log` 已记录。
- `v43b/run-v43b.ps1` 在 v43 脚本基础上增加：live-log 一旦出现 `owner=2` 即记录 `PANIC OBSERVED IN LIVE-LOG`、强制抓一张 panic 截屏，3s 后跳出观察循环并向常驻 loader 发送 `oem reboot`，再等待 ADB/fastboot 重新枚举；若 live-log 始终未出现 `owner=2`，则保持 120s 观察窗口后在窗口末尾发送 `oem reboot`（兜底）。
- v43b 固件/脚本已同步到 Windows `v43b/`，`Parser::ParseFile` 返回 `PARSER OK`；但准备实机运行前 Windows 主机在 15:57:37–15:58:14 轮询中已看不到任何 `USB\VID_22D9*` 节点，`adb devices` 与 `fastboot devices` 均为空，因此 v43b 尚未实机执行（`v43b device_tested=false`），下一步需用户重新插线并点亮手机。

## 双端同步与归档

- VM 侧已同步到 Windows 仓库 `C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady\v43\`：
  - `Mu-fairlady-v43.img` 3,313,664 B SHA-256 `4f884ad43685c4833d9eace5d98163392c67a3e90d8ca5d763403f23e32e1dae`
  - `Mu-fairlady-payload-v43.img` 188,743,680 B SHA-256 `f3614d298b13b7c63dc8a6b49402d083975833c83d7ddb2ebf6a3cbb0a6d96b7`
  - `run-v43.ps1` 10,512 B SHA-256 `adc625135570439ac8010b0ed1e2e907f7b82af63ef374e913ae5711b1286f48`
  - `payload-v43.json`、`verify-v43.log`；Windows `Parser::ParseFile` 检查 `PARSER OK`。
- 共享临时 CDN：firmware `https://aka.doubaocdn.com/s/LfGhnAF5lq`、payload `https://aka.doubaocdn.com/s/wDIE8xNfcM`、run 脚本 `https://aka.doubaocdn.com/s/mr4yEkUoF2`、manifest `https://aka.doubaocdn.com/s/3BaTwskfcp`、verify 日志 `https://aka.doubaocdn.com/s/AMkGyjHS6J`。
- v43b 已同步到 Windows `v43b/`：`Mu-fairlady-v43b.img`（3,313,664 B，SHA-256 `f0f16937...9d0aa`）、`Mu-fairlady-payload-v43b.img`（188,743,680 B，SHA-256 `f3614d...96b7`，与 v43 payload 相同）、`run-v43b.ps1`（11,046 B，SHA-256 `803bf503...0acbe`）、`payload-v43b.json`（2,124 B，SHA-256 `b5abd6f7...23dd`）、`verify-v43b.log`（836 B，SHA-256 `eb88a11b...945b10`）。CDN：firmware `https://aka.doubaocdn.com/s/bJ41NFcmcu`、run 脚本 `https://aka.doubaocdn.com/s/5VDGcBJmnS`、manifest `https://aka.doubaocdn.com/s/avqGCrQRAA`、verify 日志 `https://aka.doubaocdn.com/s/h9l7hZuufg`。`v43/evidence-v43/` 已回传 VM 并归档。

## 风险边界与下一步

- 下一步仅在手机重新于 Windows 主机枚举（ADB 或 bootloader fastboot）后执行一次 `pwsh -NoProfile -File .\v43b\run-v43b.ps1`：验证 `oem live-log` 是否出现 `owner=1`、`S0 LIVE_INIT`、stage ring 与 panic 时 `owner=2`/`panic_reason`，以及是否显示 `LIVE OBSERVER WAIT REBOOT` 并在脚本发送 `oem reboot` 后重新枚举 ADB。若仍 `owner=0`，需检查 alias/邮件箱可见性或把 XNU 解析器改为显式支持 `0x` 前缀后重建内核。
- 约束不变：RAM-only，`fastboot boot` → `fastboot stage` → `oem ramdisk`；不 flash/erase、不写 UFS/GPT/userdata/NVRAM、不持久化 `set_active`、不改 xbl/abl/厂商 PE32、不手改 `kernel.json`、不重跑 GptMaint/M2。即使 v43b 远程 `oem reboot` 成功，也只证明本次 RAM-only 观察与复位链路，不代表挂根/Data seed/launchd/用户态/桌面。
