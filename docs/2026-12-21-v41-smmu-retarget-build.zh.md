# 2026-12-21 v40 实机结果与 v41：UFS SMMU 既有 stream 重定向到新 bypass bank（构建 run57 + Windows 同步）

## 结论与当前状态

- **v40 实机已执行并失败于 SMMU planning**，不是挂根、不是 launchd、不是桌面：
  - 红框 `PANIC CONFIRMED`，`STG=S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING`
  - `REASON UFS ROOT FAILURE: RESERVED CONTEXT BANK NOT BYPASS STAGE=SMMU PLANNING RESULT=`
  - 底部 `V31 LOGO MODE S6.3 S6.03 IOFINDBSD_WAIT_ROOT_MATCHING` / `PROGRESS BAR PRESERVED`
- 与 v39 的 `CONFLICTING UFS STREAM MAPPING ... RESULT=60` 相比，v40 已通过“唯一、未 mask、TRANSLATE、独占”的既有 stream 0x60 检查，但在 v40 要求旧 bank 必须已经是干净 bypass（`SCTLR==0 && CBAR==0x10000 && (CBA2R & ~1)==0`）时被拒绝。最符合现有证据的情况是：固件在 apps SMMU 上给 stream 0x60 留了一个真实的翻译态/非 bypass 配置 context bank（共享 bank 会报 `already used`，而非本错误）；照片未显示 bank/SMR/S2CR 细节，最终由下一次实机确认。
- **v41 已完成源码修复、本地/CI 门禁、run57 内核与 180 MiB 最终 payload 组装、离线校验、Windows 双端同步与脚本语法校验**；尚未做 v41 实机。`device_runtime_tested=false` 仍成立，无挂根、Data seed 初始化、launchd、用户态或桌面证据。
- 设备目前仍在 v40 panic 画面且 USB 离线（Windows 只读检查 `adb devices`、`fastboot devices` 均为空），需要用户物理冷启回 Flyme 或 bootloader 后执行 `v41\run-v41.ps1`。v37 写盘/GPT/M2/unixnu/NVRAM 未重跑、未再写任何 UFS/GPT/userdata/NVRAM；未 flash/erase、未改 xbl/abl/引导链/厂商 PE32、未手改 kernel.json、未持久化 set_active。

## v40 实机证据（2026-12-21，Windows LULUZ）

- 流程：`adb reboot bootloader` → `fastboot boot v37\Mu-fairlady.img`（v11）→ `fairlady-uefi` → `stage v40 payload` → `oem ramdisk`；全程 RAM-only。
- 实机日志：`oem ramdisk` 后约 0–9.3 s 采集 7 份 504 B OEM 日志与 7 张 UniXNU 菜单截屏（`v40_screen_9p3s.bmp` 4 MiB 传输中断无效）；约 11.56 s `fairlady-uefi` 消失，`fastboot devices` 与 `adb devices` 均为空。
- 照片与归档：
  - `v40/evidence-v40/v40_smmu_reserved_not_bypass_photo.jpg`：1,695,653 B，SHA-256 `fe31c447f01d15d5dbf03d2698205b535e5dc77233b509ac9f8d189ea77bd82c`（CDN `https://aka.doubaocdn.com/s/nv512Ah231`）。
  - `v40/evidence-v40/v40_smmu_reserved_not_bypass_crop.png`：3,519,665 B，SHA-256 `849a8fd3047a25b07ab7a65eb6cccd67c0728a28bd22032febafff779222990d`。
  - `v40/evidence-v40/v40_runtime_logs_20261221.zip`：113,025 B，SHA-256 `662bbece0b7130ab567bfd2f1a6cf40afc7417020b1a2aee9f9de96b17c4056b`（CDN `https://aka.doubaocdn.com/s/yZkZpd1rX2`），含 `fastboot_v40.log`、8 份 OEM 日志、`v40_screen_8p0s.jpg`、payload manifest 与 run-v40.ps1。
  - 结构化记录：`v40/evidence-v40/runtime_result.json`。

## v41 修复内容（commit `da2e6d3`）

1. `xnu12377/files/bsd/dev/fairlady/SmmuTakeover.h`
   - 将原 top-8 分配循环抽为 `planUfsSmmuAttempts(..., maxAttempts)`，`planUfsSmmu()` 保持原 8 次上限与全部检查不变。
   - 新增只读 `planFairladySmmu()`：先运行 v40 `planUfsSmmu()`；仅当错误为 `reserved context bank not bypass` 或 `reserved context bank already used` 时，重新扫描并要求唯一、未 mask、有效 slot、S2CR TYPE=TRANSLATE、旧 bank 在范围内。
   - 规划时通过只读包装隐藏**仅本 stream 的 SMR slot**，并把旧 bank 的 SCTLR 读值临时 `|1` 标记为不可选；其他 stream 保持可见，因此共享 bank 和翻译态 bank 都不会被写入/关闭。随后在 bank 69..1 中搜索全新 bypass bank（排除旧 bank，覆盖 top-8 全被固件占用的场景）。
   - 目标不是复用且与旧 bank 不同才形成 retarget：保留原 `matchSlot` 与旧 `SMR`，只把新 `S2CR` 指向新 bank；失败则原样返回 v40 错误与 `smr/s2cr`。
   - 新增 `configureFairladySmmu()`：写入前确认旧 SMR/S2CR 未变化；调用原 `configureUfsSmmu()`；retarget 成功后回读新 SMR/S2CR，并确认旧 bank 的 `SCTLR/CBAR/CBA2R` 完全未变，否则返回 `preserved SMMU context changed`。
   - planner/configure 均不修改旧 context bank，不写 live 翻译寄存器；只重定向本 UFS stream 0x60 到全新 bypass context。
2. `xnu12377/files/bsd/dev/fairlady/NativeUfs.cpp`
   - `smmuBypassStream()` 改调 `planFairladySmmu()`；plan 失败时用 `CONFLICT` / `NOT_BYPASS` / `BANK_USED` 短码组装 `SMMU %s smr=%08x s2cr=%08x` 诊断（96 B 缓冲，屏幕可能仍截断尾部）。
   - retarget 成功路径 IOLog `FAIRLADY XNU V41 SMMU RETARGET oldbank=%u oldsmr=%x olds2cr=%x newbank=%u`；`startRoot()` 保留 v40 marker 并新增 `FAIRLADY XNU V41 SMMU RETARGET fallback`。
3. `tools/test-fairlady-smmu-planner.cpp`
   - 保留全部 v40 断言；新增 v41 retarget 单测：翻译态/非 bypass 旧 bank 保留并分配 top bank、旧 bank 共享时另一 stream 不动、旧 bank 在 top bank 时跳至下一 bank、旧 bank 0 可用作旧映射、top-8 全占用时向下找到 bank 61、干净独占 bypass 仍走无写复用、masked/重复/非 TRANSLATE/无既有匹配时绝不猜配或 retarget、规划后 slot 变化时在任何写前拒绝。
4. `.github/workflows/xnu.yml`
   - step 12 单测扩展覆盖 v41；源码与产物门禁增加 `UfsSmmuRetargetPlan`、`planFairladySmmu`、`planUfsSmmuAttempts`、`configureFairladySmmu`、`UFS stream changed since planning`、`preserved SMMU context changed`、`FAIRLADY XNU V41 SMMU RETARGET`、`SMMU %s smr=%08x s2cr=%08x` 等检查；v38/v40 原有门禁全部保留。

## v41 CI 与构建门禁（run57）

- CI：`https://github.com/luuuzzzz/UniXNU-fairlady/actions/runs/50718017393`，run_number 57，job id `156503572187`，head `da2e6d3974c338474f3c7502af9063ed35ad4937`，conclusion `success`（`updated_at=2026-12-21T03:20:44Z`）。
- artifact：`fairlady-xnu-57`，id `17403884490`，235,842,269 B。
- step 12（单测）输出：
  - `PASS: v41 retarget preserves old context, skips occupied banks and refuses ambiguous mappings`
  - `PASS: v40 lower-bank/bank0 reuse, exclusivity, precise refusal, CBA2R repair`
  - `PASS: SMMU geometry/conflicts, VA64 high-DMA regression, full-range width limits, ordered configuration, reuse/repair and blocked-write refusal`
- step 15 输出：`PASS: real XNU panic/with_options/with_data wrappers, native va_list, early common hook and inactive fallback`。
- 完整 CI 日志：`v41/logs/actions-ci-run57-job.log`，3,265,877 B，SHA-256 `9916855825fbef466762ad19de59af5635d1d36184c1ea23d371ba35059e83cc`。

## v41 产物与哈希

| 文件 | 字节数 | SHA-256 |
| --- | ---: | --- |
| `v41/kernel/kernel.macho` | 138,664,504 | `066525d20c0dec72de37d37c82fb29403ea83c915b5dc65f63f303c415689f45` |
| `v41/kernel/kernel.json` | 15,342 | `454ff9c332852565317c02cf816fdc2f565ed6cef6602cd6ef0b015ae8719d01` |
| `v41/Mu-fairlady-payload-v41.img` | 188,743,680（180 MiB） | `3bf9d4e578448d9f95079c596a20a25b8cb95e4077103580a879c0d3f5487dd7` |
| `v41/payload-v41.json` | 2,054 | `2d94a0fe2eef03d756539004f355c6349eb6e1596431afbd14e41cf84a233e88` |
| `v41/payload-root/EFI/UniXNU/Payloads/kernel.macho.adt` | 11,604 | `1f3e8171a32e175f56722224200859e3288cf498898d95cda9adfb791c45a312` |
| `v41/run-v41.ps1` | 9,672 | `77d165b03039367ac295371baf08f1ccac1c68f6f20eace15a686c8dba5e7968` |

- 内核静态：`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`；v38 VerifiedRoot 三策略仍为 `policy_count=3`（OS/SystemOS/AppOS 三窗 UUID、key anchor、policy table exact 均通过）。
- 二进制字符串确认：`FAIRLADY XNU V40 SMMU REUSE existing-bank`、`FAIRLADY XNU V41 SMMU RETARGET fallback`、`FAIRLADY XNU V41 SMMU RETARGET oldbank=%u oldsmr=%x olds2cr=%x newbank=%u`、`SMMU %s smr=%08x s2cr=%08x`、`UFS stream changed since planning`、`preserved SMMU context changed`；符号表包含 `planFairladySmmu`、`planUfsSmmuAttempts` 等模板实例。
- 最终 payload 离线校验（`tools/verify-v38-final-payload.py`，`verified=true`）：180 MiB 上限满足；保留 DarwinBoot.efi、packed 44 GiB Data seed（`de31befd...`）、trustcache（`ff0ed48a...`）、root-matching XML SHA `47c22029...` 与 kernel args `native-ufs-root=1 native-ufs-diagnostics=1`。ADT 哈希变化仅因每次重建重新生成 `random-seed`，不影响布局与门禁。

## Windows 同步与下一次实机步骤

- Windows 路径 `C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady\v41\` 已下载并核对：
  - `Mu-fairlady-payload-v41.img` 188,743,680 B，SHA-256 `3bf9d4e5...487dd7`；
  - `payload-v41.json` SHA-256 `2d94a0fe...233e88`；
  - `run-v41.ps1` SHA-256 `77d165b0...5e7968`，PowerShell 7.6.4 语法检查 `PARSER OK`。
- 传输：payload `https://aka.doubaocdn.com/s/aWCCwN5CLV`；manifest `https://aka.doubaocdn.com/s/nP01nsPTP1`；script `https://aka.doubaocdn.com/s/1V9KvXA57F`。
- 下一步仅需用户物理重启手机，使其重新出现在 `adb devices` 或 `fastboot devices`（序列号 `3B164G01TZH00000`），然后执行：
  - `cd C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady`
  - `pwsh -NoProfile -File .\v41\run-v41.ps1`
- 脚本仍是单次 RAM-only：`fastboot boot v37\Mu-fairlady.img` → 等 `fairlady-uefi` → `stage v41 payload` → `oem ramdisk`；无 flash/erase/UFS/GPT/userdata/NVRAM 写、无持久化 set_active。

## 风险边界与待确认问题

- v41 是否能在实机找到全新 bypass bank、旧 stream 0x60 的 SMR/S2CR 实际值、以及重定向后能否越过 root matching，都必须由下一次实机照片/日志确认，不能预先推断挂根或桌面。
- 若实机仍失败：观察 `SMMU CONFLICT/NOT_BYPASS/BANK_USED smr=... s2cr=...` 短诊断或完整 panic；`preserved SMMU context changed` 表示旧 bank 寄存器被硬件/其他主控改动，需保守停下分析。`fairlady_panic.c` 96 B 截断缓冲尚未修改，可能只显示诊断前缀。
- 越过 SMMU 后的下一批潜在问题（UFS root matching 后续、Data seed 初始化、launchd、用户态/桌面、XNU DWC3/eUSB2 USB 缺失导致 panic 后仍离线）仍未验证；panic 自动复位与 Ace5 式 loader 观察方案尚未开工。