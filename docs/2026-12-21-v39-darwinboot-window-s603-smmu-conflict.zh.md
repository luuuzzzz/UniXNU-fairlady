# OnePlus 15T / PLZ110（fairlady，SM8850）v39 RAM-only 实机与 S6.03 SMMU 冲突分析报告

日期：2026-12-21
范围：OnePlus 15T / fairlady / PLZ110 / SM8850，Flyme 12.7 基线，UniXNU iOS 26.6.2 23G90（source-only XNU 12377.121.6）
本版状态：**v39 修复 DarwinBoot 128 MiB 内核读缓冲上限并在实机完成一次 RAM-only 启动，越过 v38 的 `Bad Buffer Size`，已进入 XNU（苹果 logo + 进度条）；随后在 `S6.03 IOFINDBSD_WAIT_ROOT_MATCHING` 因 SMMU planner 报 `conflicting UFS stream mapping` panic。未挂根、未到 launchd/桌面；v39 未执行任何 flash/erase/UFS/GPT/userdata/NVRAM 写。**

## 1. v39 最小修复：DarwinBoot 内核读缓冲

- v38 实机照片显示 UniXNU 菜单 `returned: Bad Buffer Size`、`drivers 1 loaded / 0 failed kits 0 acpi 0`。根因：`drivers/DarwinBoot/DarwinBootPkg/Driver/DarwinBoot.c` 的 `Boot()` 用 `ReadFile(Root, KernelPath, SIZE_128MB, ...)` 读取内核，128 MiB 上限为 134,217,728 B；v38 内核 138,663,856 B 超出 4,446,128 B，`ReadFile` 返回 `EFI_BAD_BUFFER_SIZE`，XNU 尚未进入。
- 最小改动：把 `Boot()` 的内核读取上限由 `SIZE_128MB` 改为已定义的 `WINDOW_SIZE`（256 MiB）；`ParseKernel` 的 254 MiB 上限与最终 `Used` 检查保持不变。v38 内核 Mach-O span 154 MiB，总占用约 155.14 MiB；ADT `/chosen/darwinboot-memory-size` 为 4.75 GiB。
- 重建 `DarwinBoot.efi` 25,600 B，SHA-256 `77cfec9ff5181b666504d08c35ea96b4a6d2b8a69e1d54e7d6f87cef2889647b`（旧 `86ae287e...`）；二进制仅 9 字节差异，反汇编确认 `mov w2,#0x8000000` → `mov w2,#0x10000000`（即 `0x08000000` → `0x10000000`，128 MiB → 256 MiB）。
- 本地源码补丁：`patches/darwinboot-fairlady-v39-source.patch`，SHA-256 `31d41c89966abab7e12e16914d189e506fff6f6d9e4812724243a9229f6bdd6b`。
- v38 失败照片归档：`v38/evidence-v38/v38_bad_buffer_size_photo.jpg`，368,852 B，SHA-256 `5e8f4668fc910df4220170f5793a63a9638fceea1006a2eae0a9d797d3e710a7`；v38 主机日志 `v38/fastboot_v38.log`（VM 归档副本在 `v39/evidence-v39/fastboot_v38.log`，5,823 B，SHA-256 `5fc519a6ca100a778e982377927dd16b34842da9a34a1adc9b16d694c54ae005`）。

## 2. v39 payload 与离线门禁

- 内核沿用 run54 产物：`v39/kernel/kernel.macho` 138,663,856 B（132.24 MiB），SHA-256 `8d3d9227cca08bbed1d3d5397459b2a264287acae09f74f7069ee84e87954af9`；`kernel.macho.adt` 11,604 B，SHA-256 `d61752e8dd89c48576d9c017110f3f94ba318eafb365b112e8a57ca12f8d2bc6`（与 v38 仅 offset `0x104..0x144` 的 64 B random-seed 不同）。
- 最终 payload：`v39/Mu-fairlady-payload-v39.img`，188,743,680 B（180 MiB），SHA-256 `3d14fec4d64bb8e807f848b4bdc7e1fcfd35ecf3410a65babb99bb36ca1ec5d9`。
- manifest：`v39/payload-v39.json`，SHA-256 `8969be446ca010f737e09a4e4ec55543e6ff42ed527aeaefbe66158daa0c8850`；`kernel_args` 保留 `native-ufs-root=1 native-ufs-diagnostics=1`，packed 44 GiB Data seed、TrustCache、`kernel.macho`/`.adt` 保留；`tools/verify-v38-final-payload.py` 通过（rc=0，`verified=true`）。
- 构建日志：`v39/build-darwinboot-v39.log` SHA-256 `68b99f10355038edda53e957f5b636e8aa90a25221104f12117dc7679cd6a876`；`v39/build-payload-v39.log` SHA-256 `fbf0ea178b042e70a62e15ce88cf8d8f39163a35ae874d78024f246f00f13c18`；`v39/verify-final-payload.log` SHA-256 `efa2682e70f705e969d3ac5b7c8a12947bc5840b1297a3b0edf6c3c05fd68ef0`。

## 3. v39 RAM-only 实机执行记录

- 执行环境：Windows 主机 `LULUZ`，`v39\run-v39.ps1`；2026-12-21 08:42:27.960–08:43:14.498（主机日志 `v39/evidence-v39/fastboot_v39.log`，7,399 B，SHA-256 `7272139ba1435b06ff21611c39e8c009c0a6e5e1a7ca24924aeb006d65bb6fee`）。
- 前置校验：`fastboot devices` 为 `3B164G01TZH00000 fastboot`；`current-slot:a`、`product:canoe`、`unlocked:yes`；v11 `v37\Mu-fairlady.img` 3,309,568 B SHA-256 `91974f659c0655c7ca259972f5e693f072703aa9784319328ea7f41abc36c494`；payload 188,743,680 B SHA-256 `3d14fec…c5d9`，门禁通过。
- 时间线：
  - 08:42:28.513 `fastboot boot Mu-fairlady.img (v11)` OK（0.267 s）；约 27.3 s 后 `fairlady-uefi` 出现（期间一度出现 `???????????? fastboot` 再短暂消失）。
  - 08:43:01.966 `stage v39 payload` OK（Send 184,320 KB，5.294 s / total 5.385 s）；08:43:02.036 `oem ramdisk` OK（0.035 s）。
  - 自适应采集 6 组（上限 6 次，在 `oem ramdisk` 后 7.7 s 停止）：`v39_oem_log_{0p0s,2p4s,3p7s,5p0s,6p4s,7p7s}.txt` 全部 504 B，SHA-256 全部 `4e1ad3915367d2d4d21973a338203d5b5705aae2022a7a5186c410d73fe2a5d2`；内容为 `fastboot ready as fairlady-uefi`、`payload volume published`、`fairlady: \EFI\UniXNU\unixnu.toml on volume 2`、`loading \EFI\UniXNU\UniXNU.efi (95232 bytes)`、`DARWINBOOT: loader v2 installed EL1`，无后续日志。
  - 6 份屏幕截图 `v39_screen_{0p0s,2p4s,3p7s,5p0s,6p4s,7p7s}.bmp` 各 9,630,774 B，1216×2640；归档 JPEG 预览为 `v39/evidence-v39/v39_screen_*.jpg`。画面为 UniXNU 0.1.0 菜单、config `\EFI\UniXNU\unixnu.toml`、单条目 `OnePlus 15T (fairlady... xnu`，倒计时依次 9、8、6、5、4、2 s，**无 `Bad Buffer Size`**，`drivers 1 loaded / 0 failed kits 0 acpi 0`。
  - 08:43:14.029（`oem ramdisk` 后 11.92 s）`fairlady-uefi` 从 fastboot 消失；随后主机 fastboot、adb、PnP `VID_22D9/18D1/05C6` 全部为空（设备 USB 消失）。
- 实机照片（用户提供）：`v39/evidence-v39/v39_s6.00_conflicting_ufs_stream_photo.jpg`，316,140 B，SHA-256 `065f930acf1530da42f85a880b0d9428dd1e25a73444ec09b974754e97153f3f`（文件名带 `s6.00`，屏幕实际 `STG` 为 `S6.3` / `S6.03`）。内容：
  - `PANIC CONFIRMED`
  - `STG=S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING`
  - `ESR=0x0000000096000047 ELR=0xFFFFFFF00E57C91C FAR=0xFFFFFFF14E3B0000 SPSR=0x42400204`
  - `REASON UFS ROOT FAILURE: CONFLICTING UFS STREAM MAPPING STAGE=SMMU PLANNING RESULT=60`
  - `ALIAS=0xFFFFFE0002000000 STAGE=0x0250 V31 REG_BT_SLOT EVT=1`
  - `EARLY DIAGNOSTIC V31 PANIC CONFIRMED`
  - 底部 `V31 LOGO MODE S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING`，`HK=1 VFOK=1 VFCL=0 UFS=0x00000000 FAST=0 REC=0 FE=2 PANS=1`，`PROGRESS BAR PRESERVED`。
- Windows 主机证据归档：`v39/v39_evidence_sync_20261221.zip`（563,485 B，SHA-256 `31509d1204145fbe2617cbd255ddeb766d915221ddefd6e933b740f87e36325a`，CDN `https://aka.doubaocdn.com/s/TAhnnhPF5z`），包含 `fastboot_v39.log`、6 份 OEM log、6 份 JPG 预览和 `fastboot_v38.log`（14 个成员；6 份原始 BMP 仍仅在 Windows 主机）。

## 4. v39 panic 静态定位

- 字符串来自 `xnu12377/files/bsd/dev/fairlady/SmmuTakeover.h`：`planUfsSmmuBank()` 在某候选 context bank 上发现匹配 stream `0x60` 的 enabled SMR，但 `matches > 1 || mask || !ourBank` 时设 `p.error = "conflicting UFS stream mapping"`。
- `NativeUfs.cpp` 的 `smmuBypassStream()` 调用 `planUfsSmmu(stream=0x60, dma, bytes, read)`；当 `plan.error` 非空时设置 `gRootDiagnostic.stage="SMMU planning"`、`result=0x60 (kIOReturnNotReady)`、`smr/s2cr=plan.smr/plan.s2cr`，调用 `rootDiagnosticFailure(plan.error)` 并 panic。
- `rootDiagnosticFailure()` 生成的完整诊断文本（含 HC/DMA/SMR/S2CR/CBAR/SCTLR 等）由 `formatUfsRootDiagnostics()` 放入内核，但 `fairlady_panic.c` 的 `char buf[96]` 只保留前 95 字符，屏幕替换换行并截断，因此照片只能看到首行 `CONFLICTING UFS STREAM MAPPING STAGE=SMMU PLANNING RESULT=60`，无法读取具体 SMR/S2CR/slot/context bank。
- v39 的 `hostBringUp()` 在调用 `smmuBypassStream()` 前已执行 `powerOnUfsController`、映射 HC、分配 DMA 和 `hostStopQueue()`；SMMU planning 失败发生在 NOP/SCSI/根 manifest/根窗口准备之前，因此尚未读取 UFS 根卷，更未发布根设备或挂根。
- v39 已证实：`DarwinBoot` 修复生效，XNU 启动到 S6.03，SMMU bypass takeover 进入 planner；未证实挂根、Data seed 初始化、launchd 或桌面。

## 5. SMMU planner 分析与 v40 最小修复（进行中）

- 旧 `planUfsSmmu()` 仅在 top 8 个 context bank（`kBankAttempts=8`，例如 `banks=70` 时 bank 69..62）上重试，且 `bankFromTop >= banks - 1` 排除 bank 0。若固件/引导链/前一个 OS 已将 stream `0x60` 映射到低号 bank（例如 bank 1 或 bank 0），所有 top-8 尝试都会看到同一个匹配 SMR 但 `!ourBank` → 每次都报 `conflicting UFS stream mapping`，最终返回第一次冲突。
- 另一类可能原因：现有 SMR 带非零 mask、存在多条匹配项、S2CR 非 TRANSLATE，或匹配 bank 的 bypass 状态不满足 `SCTLR==0 / CBAR==0x10000 / CBA2R&~1==0`；仅凭 96 字符截断的 v39 照片无法区分。
- v40 最小改动（不放开安全门禁）：
  1. `SmmuTakeover.h` 新增只读 `scanUfsSmmu()`，先在全部 SMR 组中查找 stream `0x60` 的匹配项；若恰有一条精确（`mask==0`、非 masked、多重匹配为 0）、`S2CR TYPE=TRANSLATE`、`bank < banks` 的既存映射，则直接定位该 bank，检查没有被其他有效流共享，并校验 `SCTLR==0`、`CBAR==0x10000`、`CBA2R&~1==0` 后复用（`reuse=true`）；即使 bank 位于低位或 bank 0 也允许复用既存的独占 bypass 映射。若不满足（例如翻译态、共享 bank、mask 非零、重复匹配），仍返回明确错误，不写任何 live context。
  2. 仅当没有既存匹配时，保持原有 top-8 新建分配策略与 `bank>=1` 限制；每个候选仍执行独占、`SCTLR.M=0`、free SMR slot 等门禁；既有上游单测全部保留通过。
  3. `NativeUfs.cpp` 保留 `FAIRLADY XNU V40 SMMU REUSE existing-bank` 版本标记；当 planner 报 `conflicting UFS stream mapping` 时，panic 诊断理由动态附上 `smr=%08x s2cr=%08x`（`rootDiagnosticFailure` 的 96 B 缓冲内尽量保留关键值），便于下一次实机照片直接区分 masked/重复匹配/非空闲 bank。
  4. `tools/build-fairlady-xnu12377.sh` staging 清单补入 `SmmuTakeover.h`，防止 CI 缓存树继续使用旧头文件。
  5. 新增仓库单测 `tools/test-fairlady-smmu-planner.cpp`（上游全部断言 + v40 低号 bank/bank 0 复用、CBA2R 修复、共享 bank 与非法状态拒绝），本地 `c++ -std=c++17 -Wall -Wextra -O2` 编译通过；`.github/workflows/xnu.yml` 增加该单测步骤及源码/内核 marker 门禁。
- 上述 v40 改动已提交 `7f0ca69` 并触发 CI run `50703841401`；**v40 内核构建、payload 组装和实机验证尚未完成**，不能把 v40 静态修复写成实机成功。

## 6. 边界与下一步

- 本轮未执行任何 flash/erase/GPT/UFS/`userdata`/`unixnu`/NVRAM 写；未重跑 GptMaint/M2；未修改 xbl/abl/引导链/厂商 PE32；未执行 `F:\beifen\Image\fastboot.bat`；未持久化 `set_active`。
- 设备在 v39 panic 后 USB 已掉线（`fastboot devices`、`adb devices`、PnP 均为空），当前需用户手动重启进入 bootloader/fastboot 才能继续下一轮 RAM-only。
- v40 首要验证目标：
  1. 若实机仍停在 S6.03/S6.04，优先读取屏幕 `REASON` 的新错误类型（`reserved context bank not bypass` / `not already used` / 带 `smr/s2cr` 的 `conflicting`），据此判断是映射翻译态、共享 bank 还是 mask/重复匹配。
  2. 若 SMMU planner 通过，观察是否继续到 UFS 根 manifest/VerifiedRoot、`S6.04` 或更后阶段；未取得实机照片前不推断挂根。
  3. 任何设备写盘仍需用户另行明确批准；仅允许 RAM-only `fastboot boot v11 Mu-fairlady.img` → `fairlady-uefi` → `stage v40 payload` → `oem ramdisk`。