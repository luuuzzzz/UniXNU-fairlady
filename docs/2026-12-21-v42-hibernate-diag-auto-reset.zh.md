# 2026-12-21 v41 实机（hibernate exit 失败）与 v42：hibernate-exit 精细诊断 + panic 30s PSCI 自动复位（run59 + 实机自动复位已验证）

## 结论与当前状态

- **v41 已实机执行并越过 SMMU retarget/request-list 阶段**，新失败点在 `S6.03 IOFINDBSD_WAIT_ROOT_MATCHING` 的 `UFS ROOT FAILURE: HIBERNATE EXIT STAGE=SMMU AND REQUEST LIST RESULT=00000000 H`。红框 `PANIC CONFIRMED`，苹果标+进度条保留；照片只截断显示首行，完整格式为 `UFS ROOT FAILURE: %s\nstage=%s result=%08x\nHC cap=...`，即失败函数是 `hostBringUp -> uicHibern8Exit()` 的 `DME_HIBERNATE_EXIT`，但 v41 没有记录子步骤寄存器，无法区分 `UCRDY` / `UCCS_TMO` / `UIC_RC` / `UHXS_TMO` / `UPMCRS`。
- **v41 未包含自动重启**：此前讨论的 Ace5 loader 常驻观察方案（CPU0 留在 loader 应答 USB、CPU1 跑 XNU、`get_staged`/`live-log`/远程 reboot）只是评估约 1–2 周、并未开工；v41 实机 panic 后设备停在红框画面且 USB 离线，仍需手动长按电源复位。这是流程疏漏，本轮已用 v42 的最小 30 秒 PSCI `SYSTEM_RESET` 自动复位补上可验证的第一步；完整 Ace5 观察方案仍是独立后续项，不是 v42 已交付能力。
- **v42 已构建、组装 180 MiB payload、离线校验、同步 Windows 并完成一次 RAM-only 实机**。实机流程正常走到 `oem ramdisk` 后约 **11.56 s** `fairlady-uefi` 消失；主机未发送任何命令、用户未手动按键，设备在 `oem ramdisk` 后 **56.09 s** 自动重新枚举为 adb 设备 `3B164G01TZH00000`；只读 `adb shell` 确认 `sys.boot_completed=1`、`/proc/uptime=20.87 85.99`、型号 `PLZ110`，说明设备确实自动复位并重新启动到 Android，而不是手动复位。**自动复位机制首次实机观测成功**。
- **本次未拍到 panic 画面**：`fairlady-uefi` 消失后主机无法读取 XNU 帧缓冲，脚本在 9.4 s 采到的是被截断的 UEFI BMP（2,097,152 B，无效），没有拍到 11.56–约 42 s 间的 XNU 红框/`AUTO RESET 30S PSCI`/`hib ...` 子步骤 token。因此：`auto_reset_observed=true`，但 `exact_hibernate_substep_captured=false`；仍无挂根、Data seed 初始化、launchd、用户态或桌面证据。
- 全程 RAM-only：`adb reboot bootloader -> fastboot boot v37/Mu-fairlady.img -> fairlady-uefi -> stage v42 payload -> oem ramdisk`；未 flash/erase、未写 UFS/GPT/userdata/NVRAM、未持久化 `set_active`、未重跑 v37 GptMaint/M2、未改 xbl/abl/引导链/厂商 PE32、未手改 `kernel.json`。

## v41 实机结果与归档（2026-12-21 11:36，Windows LULUZ）

- 流程：`fastboot boot v37\Mu-fairlady.img`（`11:36:17.976` OK）→ `fairlady-uefi`（`11:36:45.288`）→ `stage v41 payload`（`11:36:51.378` OK）→ `oem ramdisk`（`11:36:51.450` OK）；采集 8 份 504 B OEM 日志（日志止于 `DARWINBOOT: loader v2 installed EL1`）与 7 张完整 BMP；`oem ramdisk` 后约 **11.56 s** `fairlady-uefi` 消失，fastboot/adb 全空。
- 判读：`STG=S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING`、`REASON UFS ROOT FAILURE: HIBERNATE EXIT STAGE=SMMU AND REQUEST LIST RESULT=00000000 H`、底部 `V31 LOGO MODE S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING` / `PROGRESS BAR PRESERVED`。说明 v41 的 SMMU retarget 成功、已接管 request list 并进入 `hostBringUp`，失败在 UFS host controller `DME_HIBERNATE_EXIT`，不是 SMMU planning、不是挂根/桌面。
- 归档：
  - `v41/evidence-v41/v41_s6.03_hibernate_exit_photo.jpg` 1,468,784 B，SHA-256 `cfff09854929c434557e0113e9f3798ba8b4299fb0fa9172dc8001b0162cac6b`（CDN `https://aka.doubaocdn.com/s/UHTp66RhPn`）。
  - `v41/evidence-v41/v41_s6.03_hibernate_exit_crop.png` 1,758,407 B，SHA-256 `d1095817399ec8072ef2d13b0fecf9bf743710151bb847ac88bbec7a5454604f`。
  - `v41/evidence-v41/v41_runtime_logs_20261221.zip` 109,866 B，SHA-256 `676104e14ed5d0b7d2b989ac38da49e50f73fbff46aae75168bf84e6aec6d98b`（CDN `https://aka.doubaocdn.com/s/wiUML1yPXd`），含 `fastboot_v41.log`、`run.json`、`v41_screen_8p0s.jpg` 与 8 份 OEM 日志。
  - `v41/evidence-v41/runtime_result.json`；`v41/run.json` 增加 `device_runtime_result`（`device_runtime_tested=true`、`no_auto_reset_in_v41=true`）。

## v42 修改内容（commit `1a53c18` + `278ef71`）

1. `xnu12377/files/bsd/dev/fairlady/NativeUfs.cpp`
   - `uicHibern8Exit()` 返回类型由 `bool` 改为 `const char *`，失败时返回具体子步骤 token：`MAP`、`UCRDY`、`UCCS_TMO`、`UIC_RC`、`UHXS_TMO`、`UPMCRS`。
   - 保存 `gRootDiagnostic.hcs/interrupt/ahit/uic[0..4]`，由 `hostBringUp()` 在调用前把 `gRootDiagnostic.stage` 设为 `"hibernate exit"`；失败时把 `hib %s hcs=%08x is=%08x a2=%08x` 写入静态 `hibDetail[80]` 并作为 `*why` 返回，供 `rootDiagnosticFailure` 显示。
   - `startRoot()` 新增 marker `FAIRLADY XNU V42 HIBERNATE_DIAG PANIC_AUTO_RESET`；未改 SMMU planner/旧 bank，未改 `fairlady_panic.c` 的 96 B 截断缓冲。
2. `xnu12377/files/osfmk/console/fairlady_early_screen.c`
   - 新增 `FAIRLADY_PANIC_RESET_SECONDS 30ULL` 与 `fairlady_panic_arm_reset(y0)`；在 `fairlady_early_panic_report` 完成 banner 与 `fairlady_redraw_fault_status()` 后调用。
   - 屏幕绘制 `AUTO RESET 30S PSCI`；用 `cntfrq_el0/cntpct_el0` 忙等 30 秒（freq=0 时 600M nop fallback），通过 `smc #0` 调用 PSCI `SYSTEM_RESET`（`x0=0x84000009ULL`，`x1=x2=x3=0`，clobber x4..x17/memory，与上游 `ArmDTPlatform::platformStageReset` SMC 约定相同）；若 SMC 返回则绘制 `PSCI RESET RETURNED` 并 `wfe` 死循环。
3. `.github/workflows/xnu.yml`
   - 源码锁与构建后校验新增 v42 markers：`FAIRLADY XNU V42 HIBERNATE_DIAG PANIC_AUTO_RESET`、`UCCS_TMO`、`UIC_RC`、`UHXS_TMO`、`UPMCRS`、`hib %s hcs=%08x is=%08x a2=%08x`、`FAIRLADY_PANIC_RESET_SECONDS`、`0x84000009ULL`、`AUTO RESET 30S PSCI`、`PSCI RESET RETURNED`、`fairlady_panic_arm_reset`，并校验 staged/built `NativeUfs.cpp` 与 `fairlady_early_screen.c`；v38/v40/v41 门禁全部保留。
4. `v42/run-v42.ps1`
   - 由 v41 模板生成，校验 v42 payload SHA-256 `5bbe97b6...da8cb3`；单次 RAM-only 流程不变。
   - post 观察循环改为轮询到 `oem ramdisk` 后 120 s，监视手机序列号经 adb/fastboot 重新枚举，记录 `AUTO-RESET OBSERVED at ...s after oem ramdisk` 或 `AUTO-RESET NOT OBSERVED ... within 120s`；不自动重跑 boot。

## v42 CI、产物与离线校验（run59）

- CI：`https://github.com/luuuzzzz/UniXNU-fairlady/actions/runs/50723839677`，run_number 59，job id `156522014681`，head `278ef715914c8c29fbc553380a196f204408a631`，conclusion `success`（`updated_at=2026-12-21T04:07:28Z`）。
- artifact：`fairlady-xnu-59`，id `17406405991`，235,843,257 B；zip SHA-256 `a88cb48b129218cc557234c2c7cf7b2fbd1ededfd5915a4db57b75ab2cf6feb5`。
- CI 步骤：step12 SMMU planner（v41 retarget + v40 reuse + upstream）PASS；Build XNU 03:56:22–04:06:43Z；Verify iOS 26.6.2/NativeUfs/payload contract 04:06:43–04:06:49Z PASS；native panic argument path 04:06:49–04:06:50Z PASS；Upload 04:06:50–04:07:09Z PASS。
- 完整 CI 日志：`v42/logs/actions-ci-run59-job.log` 3,268,464 B，SHA-256 `100d3bfaf8f3f7ee5ba0a7538e1ae0cb9041aae0e56ec463c8ecc82cd75f849b`。

| 文件 | 字节数 | SHA-256 |
| --- | ---: | --- |
| `v42/kernel/kernel.macho` | 138,664,568 | `d2dfcf9a2431bb7d682bd06d4da049523d64178e1000da5ab592a8180233fb83` |
| `v42/kernel/kernel.json` | 15,342 | `96c40e116c7c2deadced59944ad7e39793fb033f6608fb2e8812d5abbcee0109` |
| `v42/Mu-fairlady-payload-v42.img` | 188,743,680（180 MiB） | `5bbe97b60d7a8c588b9401cec5730c5f28499bfff570a76d2dbf74f069da8cb3` |
| `v42/payload-v42.json` | 2,054 | `48d0c386b60197cd6fe795b81b965f107d6c8daf83c74a4831b8de09aa932b02` |
| `v42/payload-root/EFI/UniXNU/Payloads/kernel.macho.adt` | 11,604 | `aa0f9556cd2856a05fcb8f76b34326f1e359ac7d8a7656bb4b28a0251bc761c1` |
| `v42/run-v42.ps1` | 10,575 | `cdc575f275268e3434477b0d4f855f8d425af92883b62b288fd24230612059fe` |

- `tools/verify-v38-final-payload.py --payload v42/Mu-fairlady-payload-v42.img --manifest v42/payload-v42.json --verification v38/verified-root/verification.json --board board.toml --kernel v42/kernel/kernel.macho` 返回 `verified=true`；180 MiB 上限满足，保留 DarwinBoot.efi、packed 44 GiB Data seed（`de31befd...`）、trustcache（`ff0ed48a...`）、root-matching XML SHA `47c22029...` 与 kernel args `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1`。ADT 哈希变化仅因重建重新生成 `random-seed`。
- 构建/校验日志：`v42/build-payload-v42.log` 5,764 B SHA `69bc91790db4029c6c50c5fbe95a5c5cd9f86d98d561b5f803e40c6ffd602a46`；`v42/verify-final-payload.log` 1,393 B SHA `c318a28a251cfee72a0fcb1de3cc576545bb9b7fbad0483de719f396389a78b7`。

## v42 实机运行结果（2026-12-21 12:28:42–12:30:26，Windows LULUZ / PowerShell 7.6.4）

- 运行前 Windows 只读检查：`adb devices` 出现 `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1`，`fastboot devices` 为空（设备已在 Flyme/Normal Android 在线，因此无需额外物理冷启）。
- 脚本逐项哈希检查通过，PowerShell 语法检查 `PARSER OK`。执行 `pwsh -NoProfile -File .\v42\run-v42.ps1`：
  - `12:28:48.865` `adb reboot bootloader` exit=0；`12:28:57.195` bootloader 出现（8.3 s）。
  - `12:28:57.481` `fastboot boot v37\Mu-fairlady.img` exit=0；`12:29:24.545` 见 `fairlady-uefi`（27.1 s）。
  - `12:29:30.666` `fastboot stage v42 payload` exit=0（5.4 s）；`12:29:30.739` `fastboot oem ramdisk` exit=0。
  - 采集到 8 份 504 B OEM 日志（内容一致，SHA `1586796e146daff9f5ff45604c85bd669a70dcb0a9f0f4544ce5cd2bf315d377`，仍只到 UEFI loader 日志）和 7 张完整 UniXNU 菜单 BMP（9,630,774 B each）；`v42_screen_9p4s.bmp` 仅 2,097,152 B，传输中途设备消失而截断无效（脚本仅检查非空文件，因此仍打印 SAVED，归档时标记无效）。
  - `12:29:42.320` `poll[11.56s] devices: []`：`fairlady-uefi` 在 `oem ramdisk` 后 11.56 s 消失，与 v41 相同时间点。
  - `12:30:26.866` **`AUTO-RESET OBSERVED at 56.09s after oem ramdisk`**：adb 重新出现 `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1 transport_id:2`，fastboot 为空；期间主机仅轮询 `fastboot devices`/`adb devices`，未发送重启/启动命令，用户未手动按键。
  - 只读事后检查：`adb shell cat /proc/uptime` = `20.87 85.99`；`getprop sys.boot_completed` = `1`；`ro.product.model` = `PLZ110`，确认是一次全新的 Android 启动完成。
- 解释与边界：从 11.56 s USB 消失到 56.09 s adb 重枚举的时间与 v42 的“panic 后忙等 30 s -> PSCI `SYSTEM_RESET` -> 冷启动约十余秒”一致；本轮首次观测到主机无需手动操作即可自动复位。由于没有在 USB 消失后拍到 XNU 红框，`AUTO RESET 30S PSCI` 屏显、`PSCI RESET RETURNED`（若 SMC 拒绝）以及 `hib <TOKEN> hcs/is/a2` 子步骤均未被直接拍下，`exact_hibernate_substep_captured=false`。仍需下一次实机由用户用手机/相机在 11.56–约 42 s 间抓拍红框，或后续落地 Ace5 loader 常驻观察方案后由主机直接取 live log，才能确定是哪一个 hibernate-exit 子步骤失败。
- 实机证据归档：`v42/evidence-v42/v42_runtime_logs_20261221.zip` 115,787 B，SHA-256 `f8052b9d6c8960e5fb0205eeeab502465f8b9a4a2ea0bc0f394ea367fb952ede`（CDN `https://aka.doubaocdn.com/s/JM2qpgAh5E`），含 `fastboot_v42.log` 14,745 B SHA `c30f7097059c807c6c6cd075fdce8da76ae247077f653e6c65faaceacca07971`、`run.json`、`run-v42.ps1`、`payload-v42.json`、`v42_screen_8p0s.jpg` 177,895 B SHA `9b485a0c05151d3dcb85e03fd1b140cc347916ce752c8260a8272737eeeedd0f` 与 8 份 OEM 日志；结构化记录 `v42/evidence-v42/runtime_result.json`，同步更新 `v42/run.json` 的 `device_runtime_result`/`host_sync`。

## Windows 同步

- Windows 仓库 `C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady\v42\` 已下载并核对：
  - `Mu-fairlady-payload-v42.img` 188,743,680 B，SHA-256 `5bbe97b6...da8cb3`（CDN `https://aka.doubaocdn.com/s/JnmfkEEVQC`）；
  - `payload-v42.json` SHA-256 `48d0c386...932b02`（CDN `https://aka.doubaocdn.com/s/f23bv40DYS`）；
  - `run-v42.ps1` 10,575 B，SHA-256 `cdc575f2...059fe`，`PARSER OK`（CDN `https://aka.doubaocdn.com/s/j6zEKoIWI4`）；
  - `run.json` CDN `https://aka.doubaocdn.com/s/Vmpmj8Ebiq`；
  - 实机证据 zip `v42_runtime_logs_20261221.zip` 115,787 B SHA `f8052b9d...52ede`（CDN `https://aka.doubaocdn.com/s/JM2qpgAh5E`），含 `fastboot_v42.log`、`v42_screen_8p0s.jpg`、8 份 OEM 日志等。
- 实机后 Windows v42 目录额外保留了 7 张完整 BMP、截断无效的 `v42_screen_9p4s.bmp`（2,097,152 B）、`v42_screen_8p0s.jpg`、`fastboot_v42.log`；设备当前在 adb 在线并 `sys.boot_completed=1`。

## 风险边界与下一步

- **自动复位已验证**，但 v42 仍只解决“panic 后不手动长按”，不是完整 Ace5 loader 观察方案：设备自动回到 Android 后不会自动再次进入 `fastboot boot/stage/oem ramdisk`，主机仍需再次运行脚本；`get_staged`/`live-log` 常驻通道与远程 reboot 命令仍未实现（此前评估约 1–2 周，是否推进待用户决定）。
- **下一步优先拿到 panic 子步骤**：设备现在 adb 在线，可立即再跑一次 `pwsh -NoProfile -File .\v42\run-v42.ps1`；运行期间请在 `oem ramdisk` 后约 **12–45 秒**（`fairlady-uefi` 消失后、自动复位前，屏幕显示红框 `PANIC CONFIRMED` 与 `AUTO RESET 30S PSCI`）拍下清晰屏幕照片，重点读 `REASON` 行的 `hib <TOKEN>` 与 `hcs=... is=... a2=...`，以及是否出现 `PSCI RESET RETURNED`。若拍到，再按 token 定位是 UIC ready、UCCS 超时、UIC result code、UHXS 超时还是 UPMCRS 检查，并做下一个最小修复。
- 不推断挂根、Data seed、launchd、用户态或桌面成功；继续禁止重跑 GptMaint/M2、flash/erase/UFS/GPT/userdata/NVRAM 写及持久化 `set_active`、不改 xbl/abl/引导链/厂商 PE32、不手改 `kernel.json`。