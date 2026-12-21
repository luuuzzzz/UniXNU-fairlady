# 2026-12-21 v40：SMMU 既有 bypass bank 复用修复、CI 构建与 RAM-only 待验记录

## 结论与当前状态

- v40 已完成最小源码修复、本地/CI 单测、GitHub Actions `run 50703841401`（run_number 56，head `7f0ca69fe9f1753d93731d5990422e6f8dae7f01`）成功、内核与 180 MiB 最终 payload 静态门禁。
- **尚未实机验证**：Windows 侧 `fastboot devices` / `adb devices` / USB PnP 均为空，设备仍停在 v39 panic 画面且 USB 掉线。`device_runtime_tested=false` 仍成立，未证明挂根/Data seed 初始化/launchd/桌面。
- 已准备好 Windows `v40\run-v40.ps1` 与 v40 payload（SHA-256 与 VM 一致）；等设备进入 bootloader `fastboot` 后执行单次 RAM-only 启动。

## v40 修复内容（commit `7f0ca69`）

1. `xnu12377/files/bsd/dev/fairlady/SmmuTakeover.h`
   - 新增只读 `scanUfsSmmu()` 一次扫描全部 SMR，记录 `matches / first slot / SMR / S2CR / masked / lastFree`。
   - 对既有 stream `0x60` 匹配：仅当唯一、未 mask、S2CR TYPE=TRANSLATE、bank 在范围内时考虑复用；并检查没有其他有效 SMR 指向同一 bank，且目标 bank 满足 `SCTLR==0`、`CBAR==0x10000`、`CBA2R & ~1U == 0`，才允许复用（包括低位 bank / bank 0）。
   - 出现 mask 非零、多条匹配、非 TRANSLATE 或 bank 越界时仍拒绝并返回 `conflicting UFS stream mapping`，同时填充 `smr/s2cr/slot/bank` 供动态诊断。
   - 无既有匹配时保持原 top-8 新建分配与 `bank>=1` 门禁。planner 仍只读，不写/禁用任何 live context。
2. `xnu12377/files/bsd/dev/fairlady/NativeUfs.cpp`
   - conflict 失败时用 96 字节静态缓冲组装 `"%s smr=%08x s2cr=%08x"` 传给 `rootDiagnosticFailure()`，便于下次实机照片尽量展示 SMR/S2CR。
   - `startRoot()` 新增 `IOLog("FAIRLADY XNU V40 SMMU REUSE existing-bank\n")` 版本标记。
3. `tools/test-fairlady-smmu-planner.cpp`
   - 合并上游全部断言 + v40 新断言：bank1/bank0 既存独占 bypass 复用、CBA2R=0 修复仅 1 次写、CBAR/SCTLR 非法拒绝、共享 bank 拒绝、masked/重复/非 TRANSLATE 冲突。
4. `tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml`
   - staging 清单加入 `SmmuTakeover.h`；CI 新增 step 12 单测及 v40 源/产物 marker 检查。

## CI 与构建门禁（run 56）

- CI run: `50703841401`，artifact `fairlady-xnu-56`（id `17398391322`，235,838,437 B），workflow conclusion `success`（`updated_at=2026-12-21T01:13:12Z`）。
- step 12 输出：
  - `PASS: v40 lower-bank/bank0 reuse, exclusivity, precise refusal, CBA2R repair`
  - `PASS: SMMU geometry/conflicts, VA64 high-DMA regression, full-range width limits, ordered configuration, reuse/repair and blocked-write refusal`
- step 15 输出：`PASS: real XNU panic/with_options/with_data wrappers, native va_list, early common hook and inactive fallback`
- 完整 CI 日志归档：`v40/logs/actions-ci-run56-job.log`、`v40/logs/actions-xnu12377-build.log`。

## v40 产物与哈希

| 文件 | 字节数 | SHA-256 |
| --- | ---: | --- |
| `v40/kernel/kernel.macho` | 138,663,776 | `f7d73beb122e7e33a0d527178a3f2371871c629d90d91873d4976b94ddd70a19` |
| `v40/kernel/kernel.json` | 15,342 | `8df29f698b6c503e51265ca9d87f542fd4a466b8e2805acbd2319a4d2b9c8631` |
| `v40/Mu-fairlady-payload-v40.img` | 188,743,680（180 MiB） | `ac9d368637573239549f9cdd46353d22339cc716fa38d1523b7de4b1178d17c6` |
| `v40/payload-v40.json` | 2,054 | `686121f2ba3424aff548538f21d77383f0ac74c388087a93ef8b5b42de94374c` |
| `v40/payload-root/EFI/UniXNU/Payloads/kernel.macho.adt` | 11,604 | `89d88de44510c9537825f3db22959ef052fd24cfcb2f0c13605a3675f9ea2832` |
| `v40/run-v40.ps1` | 9,673 | `553cae209b00afd44a316ecdc2e8342efc691d9fb4af63360a29a9a6745b8f46` |

- 内核静态确认：Mach-O arm64 thin executable，`loadable=true`，`instruction_relocation_complete=true`，`runtime_qualified=true`，`device_runtime_tested=false`；`kernel.json` 内 v38 VerifiedRoot 三策略（`policy_count=3`、三窗 UUID、trusted-key anchor、policy_table_exact）全部通过。
- 二进制字符串确认：`FAIRLADY XNU V40 SMMU REUSE existing-bank`、`NATIVE_UFS smmu: %s slot=%u smr=%x s2cr=%x`、`%s smr=%08x s2cr=%08x`；符号表含 `__ZN9NativeUfs11inspectSmmuEv` 等 NativeUfs 符号。
- payload 离线验证：`tools/verify-v38-final-payload.py` 返回 `verified=true`；180 MiB 上限满足（`within_180mib_limit=true`），保留 `DarwinBoot.efi`（`77cfec9f...`）、packed 44 GiB Data seed（`de31befd...`）、trustcache（`ff0ed48a...`）、三段 root-matching XML SHA `47c22029...` 与 kernel args `native-ufs-root=1 native-ufs-diagnostics=1`。
- ADT 哈希与 v39 不同仅因 `random-seed` 64 字节 `os.urandom(64)` 每次重建重新生成；root-matching XML 内容与哈希保持 `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`。`kernel.macho.adt` 为 v40 新生成，重建消耗时间戳/随机 seed，不影响布局与门禁。

## Windows 同步与实机脚本

- Windows `v40\Mu-fairlady-payload-v40.img` 已下载并核对 188,743,680 B / SHA `ac9d3686...17c6`；`payload-v40.json` SHA `686121f2...361`；`run-v40.ps1` 从 v39 模板生成并核对 SHA `553cae20...6f46`。
- 传输：payload `https://aka.doubaocdn.com/s/nyVljGufQm`；manifest `https://aka.doubaocdn.com/s/1DHLgMBSqb`；run-v40.ps1 `https://aka.doubaocdn.com/s/bpsRv9EHTf`。
- 脚本保持 RAM-only 流程：`fastboot boot v11 Mu-fairlady.img` → 等待 `fairlady-uefi` → `stage v40 payload` → `oem ramdisk`；无 flash/erase/UFS/GPT/userdata/NVRAM 写、无持久化 `set_active`。
- v40 脚本将采集尝试上限从 `attempt>=6` 提高到 `attempt>=12`（v39 在 7.7 s 提前停止），并保留 25 s 窗口、设备消失后 5 s 停止及 3 s 后验观察（不再提前截断采集窗口）。

## 待办 / 风险边界

- 设备当前 USB 掉线，必须由物理侧进入 bootloader（`fastboot devices` 出现 `3B164G01TZH00000 fastboot`）后执行 `v40\run-v40.ps1`。
- v40 仅复用已有唯一、未 mask、TRANSLATE 且 bypass 的独占 bank；如果实际硬件为共享 bank、masked/重复 SMR、翻译态 bank，仍会按明确诊断拒绝；实机结果才能区分。
- 当前未修改 `fairlady_panic.c` 96 B 截断缓冲（只增加 SMR/S2CR 信息，可能仍只显示首行片段）；未扩大 rootDiagnosticFailure 文本；不改写 live SMMU context 属于刻意保持低风险。
- v39/v40 仍无 USB DWC3/eUSB2 驱动，挂根之后的外设验证仍需后续版本；`device_runtime_tested=false` 未变。