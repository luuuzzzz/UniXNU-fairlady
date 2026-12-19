# fairlady（OnePlus 15T / SM8850）iOS 26.6.2 桌面路线静态对齐与阻塞报告

日期：2026-12-19（VM 静态工作；无实机、无内置存储写入、未改厂商 PE32）
参考：K90 Ultra / warsaw 报告 `docs/2026-12-06-full-report.zh.md`
（本地 `/tmp/refs2/k90_full_report.zh.md`，SHA-256 `23b8ee75ca6236b6ba38236528aa90506aeedd01296f399bfa71e4be9191cde8`；
参考仓 `https://github.com/942314336/hackios-redmi-k90-ultra-warsaw` commit `ba9f321ca721b544e951eaac273f760f19796a33`）。
机器可读配方：`resources/fairlady-ios26-recipe.json`；资源清单：`resources/fairlady-userland-resources.json`（schema 2）。

> **2026-12-19 状态更新（run24 后）**：xnu-12377.121.6 + annibale 源内核构建链已提交 fork（`edaa3c9` → `f192289` → `6bc3fc9` → `db9dc5b` → `9324211` → `0de1dd9` → `9d44ff5` → `5073e4c` → `e5e3d46`）。run 17 缺 nproc、run 18 stale NativeUfs 取消、run 19 资格解析错误取消、run 20 缺 `IOKit/storage` 头、run 21 缺 `TargetConditionals.h`、run 22 构建出内核但旧资格脚本把全零 `__PRELINK_*` 占位段误判、run 23 因 annibale panic 门禁适配取消，均原样归档（`gh-run-17`..`gh-run-23`）。**run 24（50478888204，head `e5e3d46`）success**：全部校验门禁未跳过，真实内核 21,120,600 B sha256 `b7e86b2977a9879d9ed454a399f2e6314e9496ed4b286932ba97dcad9ebb0165`，`kernel.json` 由二进制推导 `loadable=true / runtime_qualified=true / instruction_relocation_complete=true / device_runtime_tested=false`；payload 188,743,680 B（180 MiB）sha256 `c0c2ecaad7cf08a1ab769a568ecbb9aa76e1d7c1e3d68a3675dee6f0092117d9`，已复制为 `v19/Mu-fairlady-payload-v19.img` 并生成 `v19/run-v19.ps1` 等。苹果标代码已编译进正式内核（`PE_init_iokit` → `vc_fairlady_boot_logo(18)`，AA616_P_7_A0020 1216×2640 GOP framebuffer），但**尚未实机，不推断显示成功**；触控 `synaptics-s3910` 仅保留配置未移植驱动；UFS 写入仍待批、未执行。`v19` payload 不含 21 GiB 完整根/桌面用户态，预期只能测苹果标/早期进度，不能据此声称挂根或进入桌面。下方 §0 第 4 条及 §2 的“阻塞”描述为历史状态，最新事实以本更新、`porting.toml` 与 `v19/v19_result.txt` 为准。

## 0. 结论（先给判断）

1. **目标已经切到参考报告的真实系统**：iOS 26.6.2 / 23G90 / iPhone18,3，用户态来自 annibale（kernel pin `8ef044f2`、userland pin `9d1d5bcc`），参考内核是自编 **xnu-12377.121.6（Darwin 25.6.0，arm64）**，loader 0 个 Apple kext，**不是**旧 iPadOS 17.7.11（21H461）NativePrelink 路线。`board.toml` 已移除 21H461 的 `[kernel.prelink]`/`[ipsw]` 并改为 `source_only=true`。
2. **报告里没有 `packed_data_ramdisk`、`size_mib` 或 `[kernel.prelink]`**：这些键来自报告第 1 节提到的 UniXNU-piano 21H461 实验（`size_mib=160`、packed ramdisk、oem ramdisk）。本仓库 `recipe.packing_parameters` 记为 `null`，不臆造。
3. **参考 iOS26 桌面路线需要 21 GiB 展开根 + 真实 UFS 分区**：`os.dmg.aea` 8.39 GB（展开 9.76 GB）、`systemos.dmg.aea` 2.01 GB（展开 5.26 GB）、`appos.dmg` 14.7 MB；`fetch.sh` 产出 rootfs 14 G + cryptex 5.9 G + App cryptex 15 M + DSC 5.9 G；安装到 UFS `darwin` 16 GiB、`darwin_var` 103.969 GiB、`darwin_nvram` 32 MiB，且需要不可逆 f2fs 缩容 + GPT 重写。**180 MiB 内存 payload 装不下，且当前约束禁止写内置存储**，所以本轮不能按参考路线真实进入桌面；必须先由用户明确是否批准 UFS 写入与完整备份/回滚，或接受不进入桌面的诊断边界。
4. **当前 fork 不能产出正式 iOS26 内核**：pinned UniXNU d9460eb 的 `feeds.toml` 只提供 `xnu-10063.141.1`，没有 xnu-12377 feed、没有 annibale 用户态集成，也未证明 23G90 kernelcache 的 slide/roots/`early_security_init` 可复用。`xnu.yml` 新增 fail-closed 门禁，在源目标不符时拒绝构建并归档日志；**不把 `kernel.json` 的 `loadable=false`、`runtime_qualified=false`、`instruction_relocation_complete=false` 硬翻为 true**，也不把 23G90 原始 kernelcache 套旧 prelink 冒充正式内核。
5. **11/11 个 IPSW 资产已下载并核验完整性**：9 个普通成员为 BuildManifest SHA-384 + 本地 SHA-256；`OS`（8,388,608,000 B）与 `Cryptex1,SystemOS`（2,013,265,920 B）是 AEA1/WKMS 容器，ZIP stored-member CRC32 与 Apple IPSW 中央目录一致（`0x0ef92c78` / `0x963017b6`），本地 raw SHA-256/SHA-384 已记录；BuildManifest SHA-384 与 raw AEA 字节不相等，故不声称其 manifest SHA-384 已匹配（见 §2）。

## 1. 参考配方提取（真实目标系统与桌面组件）

| 项目 | 参考报告值（warsaw / K90 Ultra） | fairlady 处理 |
|---|---|---|
| OS / build / product | iOS 26.6.2 / 23G90 / iPhone18,3 | 已写入 `board.toml [ios26]`、`[ipsw]` 和资源清单 |
| XNU | 自编 xnu-12377.121.6，Darwin 25.6.0，arm64；产物 `mach.development.bcm2837` 21,376,520 B / 92,410 symbols | **阻塞**：fork pinned 源只有 10063.141.1，需移植 xnu-12377/annibale |
| loader | `loader-phone.efi` 157,184 B；loader 镜像 96 MiB；最终 0 个 Apple kext | 不沿用 21H461 prelink；unixnu loader 仍需按 annibale 方案改造 |
| userland pins | annibale kernel `8ef044f2`、userland `9d1d5bcc` | 只记录 pin；未集成 |
| IPSW 资源 | OS `os.dmg.aea`、SystemOS `systemos.dmg.aea`、AppOS `appos.dmg`、StaticTrustCache、SystemTrustCache、AppTrustCache、root_hash、DeviceTree | 已建立 11 项资源清单，9 项已验证，2 项大文件未完成 |
| 根布局 | rootfs 14 G + cryptex 5.9 G + App cryptex 15 M + DSC 5.9 G = 21 G | 180/192 MiB RAM payload 不可行 |
| 分区 | `darwin` 16 GiB、`darwin_var` 103.969 GiB、`darwin_nvram` 32 MiB；f2fs 缩容 + GPT 重写 | **未批准，绝不写 UFS**；LBA/UUID 待真机核对 |
| 覆盖层 | `root26.apfs` 6,410,240 B（修 AIR 前 4,194,304 B），只装 `/fw/gen80000_zap.mbn`（12,088 B，warsaw 专用）与 `/lib/libannibaleair.dylib`（14,456,000 B，sha 前缀 `4cf3431d`） | 这是 6.4 MB 覆盖层，**不是完整根**；gen80000_zap/libannibaleair 需 fairlady 专属构建 |
| 报告载荷/工作集 | 修 AIR 后 payload 32,139,000 B；desktop1 私有工作集 51,013,285 B | 仅记录，不直接套用 |
| 显示/触控 | 参考设备 P12X 1280×2772、Goodix GT9916K，`touchscreen=2` | **不适用 fairlady**；fairlady 是 AA616_P_7_A0020 1216×2640 + synaptics-s3910 |
| 打包参数 | 报告不存在 `packed_data_ramdisk`、`size_mib`、`[kernel.prelink]` | `packing_parameters.* = null`，不编造 |

### 1.1 `board.toml` 修改草案（已写入工作区）

- `[board] os_profile = "ios-26.6.2-23G90"`；description 标为 iOS 26.6.2 desktop-target bring-up。
- 新增 `[ios26]`：`target_os/target_build/target_product/target_xnu/target_darwin`、annibale pins、`root_required_bytes_gib = 21`、`reference_uses_prelink = false`、`reference_packed_data_ramdisk/reference_size_mib = "not-in-reference"`、`ram_root_feasible = false`、`requires_ufs_partition = true`。
- `[kernel] source_only = true`；删除旧 `[kernel.prelink]`（31 roots、slide `-0x1000000`、AMFI early init `0xfffffff005ab4ae0`、解压 kernelcache SHA-256 `f18b4df8…69de7` 均属 21H461 退休模板，不能带入 23G90）。
- `[ipsw]` 改为 iPhone18,3 / 26.6.2 / 23G90 / v57ap / chip_id 33104 / board_id 8，fetch 列表 11 项；`[ipsw.sha256]` 只放本地核验过的 9 个 SHA-256 pin，OS/SystemOS 未完成前不写。
- 保留 `[payload] size_mib=180`、`dram_size="0x80000000"`、`[payload.adt] owned_memory_size="0x130000000"`；**dram/owned memory 仍待真机 `/memory/reg` 核对，不盲改**。
- 未设置 `[payload.adt].packed_data_ramdisk`（参考配方没有；且内存卷不可承载 21G 根）。

### 1.2 `configs/fairlady_defconfig` 修改草案（已写入）

- `CONFIG_XNU_CRYPTO_BOOTSTRAP="source"`（原 `"prelinked"` 仅属 21H461）。
- 保留 `CONFIG_XNU_NATIVE_UFS=y`、`CONFIG_XNU_TRUST_CACHE_RUNTIME=y`、`CONFIG_XNU_NATIVE_PAN=y`、`CONFIG_XNU_BOOT_PROGRESS=y`、`CONFIG_XNU_EARLY_BOOT_PROGRESS=y`、`CONFIG_XNU_ARM_DT_PLATFORM=y`、`CONFIG_XNU_ARMCPU=y`、`CONFIG_XNU_NATIVE_ARCH_TIMER=y`、`CONFIG_XNU_NATIVE_CS_HASH_CACHE=y`、`CONFIG_XNU_DT_PANIC_REGION=y`；关闭 MOCKFS 探针。
- 不写虚假显示/触控 Kconfig：`CONFIG_XNU_NATIVE_LEGACY_DISPLAY` 保持未启用（缺 archive/source gate）；`fairlady-touch`/`touchscreen=2` 不添加。

### 1.3 `.github/workflows/xnu.yml` 修改草案（已写入）

- Prepare 门禁：断言 `os_profile=ios-26.6.2-23G90`、`[ipsw]` 身份与 URL 与资源清单一致、`target_xnu=xnu-12377.121.6`、`source_only=true`、无 `[kernel].prelink`、defconfig 为 source 模式且无 MOCKFS、manifest ≥8 个 verified 资源、SHA-384（96 hex）与 SHA-256（64 hex）分开。
- Fetch 后新增 **fail-closed 源目标门禁**：若 `feeds.toml` 不含 `xnu-12377.121.6` / `version = "12377.121.6"`，打印 BLOCKED 并退出，保留日志归档；不构建 21H461/10063 内核冒充 23G90 目标。
- Verify 门禁更新为 iOS26 语义：检查 `NativeUfs.cpp` power-on/HIBERN8/SMMU 1 MiB、SMMU `0xd0000` 不存在、AMFI null-guard patch、manifest 身份与 SHA 长度、薄 arm64 Mach-O >16 MiB、payload.json 与 payload.img 一致；原 panic-entry 与 test-adt/console 测试保留。
- 每次失败日志由 `Upload the kernel, payload and logs` (`if: always()`) 原样归档；**不跳过 verify**。

## 2. 资源与校验（已区分 SHA-384 / SHA-256）

- `resources/fairlady-userland-resources.json` schema 2：11 个组件，`manifest_digest_sha384` 是 BuildManifest 的 48 字节 Digest（hex 96 字符），`extracted_sha256` 是本地同一成员提取字节的 SHA-256（hex 64 字符）；**两者绝不混用**。
- 已核验（SHA-384 manifest + 本地 SHA-256，缓存 `.cache/ipsw/23G90/`）：
  - KernelCache：raw 22,036,069 B，SHA-256 `ca27ef86…1da7`，SHA-384 `0b5988ef…2886`；解压 72,712,192 B，SHA-256 `a17cd978b8c20c5a1099d2bbd5a142e5cbc80f36fc85a6676d4b7fa9ea7d6165`。
  - StaticTrustCache（85,897 B，`62fc3cfb…aad5`）、Cryptex1,SystemTrustCache（2,807 B，`30310e18…cf4f`）、Cryptex1,AppOS（14,680,064 B，`a2feda11…ec2b`）、AppTrustCache（431 B，`8473b31e…f9e9`）、AppVolume root_hash（229 B，`c651c802…c9c3`）、SystemVolume root_hash（229 B，`6110e736…39c3`）、Cryptex1,SystemVolume root_hash（229 B，`67077b46…1e48`）、DeviceTree（67,878 B，`912c9f38…220a`）。
- **OS / SystemOS 大 AEA 已补齐（新发现，重要边界）**：使用 `tools/parallel_fetch_fairlady_aea.py` 多线程 Range 续传下载并逐字节校验 ZIP CRC32：
  - `OS`：`094-96558-090.dmg.aea`，8,388,608,000 B，ZIP CRC32 `0x0ef92c78` 匹配；raw SHA-256 `6f0a09d97dcb687987c4e16916270ec765ff1660fed9fe05fa6cb118da9c866c`，raw SHA-384 `56879259eef3ff2646a2c7314657eac2c77025a98ce9e36a2f4a98e7fbeb71c1f02862f8941f3c10562527941bebfb91`。BuildManifest Digest 为 `e606feed…aeae`，与 raw SHA-384 **不同**。
  - `Cryptex1,SystemOS`：`094-95851-092.dmg.aea`，2,013,265,920 B，ZIP CRC32 `0x963017b6` 匹配；raw SHA-256 `4b46576ee03e8b4353b443a1343f4851014172d978ae75128f5a1f2b654862d2`，raw SHA-384 `81c6faed7ae84f0f476fffa76aa4358950c691bbd838faf7856b1d2850eee7bf8eeeffe6853608dd0c360c7267afc6d3`。BuildManifest Digest 为 `a1046f5c…8668`，与 raw SHA-384 **不同**。
  - 两个独立下载均得到同一 raw SHA-384，且文件头为 `AEA1` + `com.apple.wkms.url`（Apple WKMS 加密容器），ZIP CRC32 与中央目录一致；因此判定 **BuildManifest Digest 并非针对 raw AEA 容器字节**（很可能是解密/还原后的负载 digest，未在本地解密，故不作已验证声明）。资源清单将 `manifest_digest_sha384`、`raw_sha384`、`extracted_sha256` 分开记录，`status = verified-on-vm-aea-zip-crc`、`raw_sha384_matches_manifest = false`、`zip_crc32_matches = true`；`board.toml [ipsw.sha256]` 已补 11 个 raw SHA-256 pin。`fetch_fairlady_ipsw_assets.py --verify-only` 已支持该语义。
- 静态审计说明（针对上一版 v18）：v18 payload 只有 kernel.macho / kernel.macho.adt / unixnu.toml 三文件，ADT memory-map 为空，无 root-matching/TrustCache/RAMDisk；`kernel.json` 五个资格标志来自上游硬编码（`native_prelink.py:246`、`emit_prelink.py:305/114`），不是可手改字段。新 iOS26 路线不是 NativePrelink，因此这些标志应作为“旧 prelink 内核未资格化”的证据保留，不能翻 true。

## 3. 并行项结论（静态，未实机）

### 3.1 NativeUfs 三个板级补丁

- 已在 `patches/unixnu-source-kernel.patch` 与 prepared tree 保留，并由新的 verify 门禁核对：
  1. power-on：`powerOnUfsController`（原 UFS 控制器未上电导致 probe 超时）；
  2. SMMU window `0xd0000 → 0x100000`（`SmmuTakeover.h` 与测试同步，测试数组 `std::array<uint32_t,0x100000/4>`）；
  3. HIBERN8 exit：`uicHibern8Exit` / `DME_HIBERNATE_EXIT`。
- `SmmuTakeover` host test 在 VM 仍 PASS（此前 fresh `./unixnu --prepare` rc=0 证据保留）；**iOS26 新源内核未构建，不声称在新内核里已验证，更不声称 UFS 挂根**。
- `[userdata]` LBA 仍是 sheng 占位；真实 fairlady LBA、Data seed、root_match_volume_uuid 未核对。

### 3.2 临时 RAM 根卷评估

- 参考配方没有 RAM 根参数；完整根/DSC 共 21 G，180 MiB（甚至 192 MiB）payload **不可能**容纳。
- 即使做“精简 RAM root 验证 prelinked kext/AMFI/IOKit”，也仅能作为诊断，不是正式 iOS26 桌面；且当前没有 xnu-12377 源内核，23G90 原始 kernelcache 不能直接套旧 21H461 prelink/slide/roots。结论：**暂不启用 RAM root，不接受“静态 exit(22) 探针”作为正式用户态**；如用户只批准非桌面诊断，再单独设计 RAM 根并明确标记 diagnostic/official=false。
- 如果未来获准 UFS：先准备 GPT/分区表/关键分区完整备份与回滚镜像、核对真实 LBA 与 UUID；写入 `darwin`/`darwin_var`/`darwin_nvram` 需单独批准，本轮未做任何写操作。

### 3.3 显示（先苹果标）与触控

- 显示参数：面板 **AA616_P_7_A0020**，1216×2640，DSC（0x12，slice 608×20，10bpc/8bpp，encoders 2，lm-split 608/608），60/90/120/144/165 Hz；UEFI GOP 1216×2640×32 bpp，pitch 4864，framebuffer 12,840,960 B；历史 v11 固件文本控制台/BootProgress 已在实机显示 panic 文本（文本路径不是 UI 路径）。
- 参考报告 P12X 1280×2772 面板参数不适用 fairlady。当前 fork 缺 `drivers/Display`、`LegacyABI.template.h`、`build-fairlady-display.py`、`libNativeLegacyDisplay.late.a` 及 AA616 RawFiles XML；不启用 fake `CONFIG_XNU_NATIVE_LEGACY_DISPLAY`。2026-12-19 已加入内核侧苹果标/进度 overlay 代码（`vc_fairlady_boot_logo`、`fairlady_logo.h`、`xnu12377/patches/0001-...patch`，见 `docs/2026-12-19-apple-logo-milestone.zh.md`），但尚未实机验证，不能声称苹果标已显示。
- 触控参数已记录到 `resources/fairlady-display-touch-config.json` 的 `ios26_desktop_requirements`：synaptics-s3910（`synaptics-tcm`）、resolution 1216×2640、SPI CS0、interrupt-parent 0x30、IRQ pin 0x9e flags 0x2008、vddi 1.8V×2 supply phandle 0x43f、attached_bus 0x74f、pinctrl 0x74a–0x74e。驱动 archive 与 SPMI/GPIO/pinctrl 运行时绑定未移植；不套用参考的 `touchscreen=2`，不添加 `fairlady-touch=1`。

## 4. 与参考报告的直接复用 / fairlady 专属待办

**直接复用**：
- iOS 26.6.2 / 23G90 / iPhone18,3 IPSW 资源身份、SHA-384/SHA-256 分离核验方式；
- annibale kernel/userland pin 与 xnu-12377 方向；
- rootfs 布局要求（OS + SystemOS + AppOS + trust caches + root hashes + Data 卷）与“RAM payload 不能替代 21 G 根”的结论；
- `GOP framebuffer → XNU BootProgress/GopFramebuffer` 交接概念；
- NativeUfs 三个 fairlady 板级补丁与 SMMU 测试保留（这是 fairlady 自身补丁，不是参考设备的）。

**fairlady 专属待办（明确未完成）**：
1. 在 UniXNU-fairlady 集成 `xnu-12377.121.6` 源构建与 annibale userland 集成（2026-12-19 代码已提交并触发 Actions run 50471760821，结果待归档；用户态集成仍未完成）；
2. AA616_P_7_A0020 面板驱动（GopFramebuffer/BootProgress 接线）与 AA616 RawFiles/init sequence；
3. synaptics-s3910 触控驱动（GeniSPI/S3910，native_owner_data_stage/fairlady_keys_stage 依赖、SPMI/GPIO/pinctrl）；
4. fairlady GPU zap 固件与 arm64e `libannibaleair.dylib` 构建；
5. fairlady UFS GPT/LBA、Data seed UUID/root matching、完整备份/回滚方案与用户批准；
6. 真机 `/memory/reg` 核对 `dram_size 0x80000000` 与 `owned_memory_size 0x130000000`；
7. 真实 APFS/UFS 根挂载、dyld shared cache、launchd/SpringBoard/桌面与苹果标实机验收（未实机前一律不推断）。

## 5. 构建与验证状态

- 本地静态门禁（2026-12-19 更新后）：`python3 scripts/test-upstream.py` 6/6 PASS；`python3 tools/validate_fairlady_config.py` PASS（11 verified resources / 11 pins）；`python3 scripts/test-adt.py` 5/5 PASS；`fetch_fairlady_ipsw_assets.py --verify-only` 11/11 通过；PyYAML `xnu.yml` 解析通过；`porting.toml` TOML 解析通过。
- 2026-12-19 晚间 xnu 源迁移：本地静态门禁仍通过；已触发 run `50471760821`（head `edaa3c9`），含 pin fetch、`tools/build-fairlady-xnu12377.sh`、真实 Mach-O qualification 与原有 Verify 门禁；构建结果待本轮日志归档后回填，未实机不推断。
- **Actions 已触发并如实失败（未绕过门禁）**：推送到 `luuuzzzz/UniXNU-fairlady` `bringup/m0-build-chain` commit `7d191ed`，run `50467515926`（run_number 15）。Prepare 门禁、Mu-Silicium 准备、宿主工具、`./unixnu fetch` 均通过；随后 **Verify reference XNU 12377.121.6 source target (fail closed)** 步骤报：
  `BLOCKED: reference iOS 26.6.2 (23G90) requires source XNU 12377.121.6 (Darwin 25.6.0) with 0 Apple kexts, but pinned UniXNU d9460eb feeds xnu-10063.141.1. Port annibale/hakios xnu-12377.121.6 into UniXNU-fairlady first; refusing to build a 21H461/10063 kernel under the 23G90 desktop target.`
  退出码 1，原样日志已归档到 `gh-run-15/run15-log-failed.txt`（4,677 B）与 `gh-run-15/artifact/`（artifact `fairlady-xnu-15`，仅 1,194 B：`logs/actions-fetch.log`、`unixnu.lock`）；没有新 kernel.macho/payload，Build/Verify 步骤未执行，不伪造成功。
- 因此本轮 **未生成 v19 payload/实机脚本**：没有通过源目标门禁的 iOS26 内核，生成 v19 只会重复“payload 缺 root / 挂根失败”的无效尝试。v11 固件、v17 最小 EL0 诊断基线、v18 旧 prelink 基线均保留不动；待 xnu-12377.121.6 + annibale 用户态集成落地后，再按同一 `xnu.yml` 重建并打包 v19、更新实机脚本与备份回滚方案。

- **最终提交复验（run 16）**：commit `a44b7d6` 再次触发 `xnu.yml`（run `50469578938`，run_number 16）。Prepare 门禁（含 11 项资源断言）、Mu-Silicium 准备、宿主工具、`./unixnu fetch` 全部通过；再次在 **Verify reference XNU 12377.121.6 source target (fail closed)** 报同一 `BLOCKED`（pinned feed `xnu-10063.141.1`），退出码 1；失败日志原文归档 `gh-run-16/run16-log-failed.txt`（4,677 B，SHA-256 `fbfa2d22b259e318397df33f9e93fc86f99f27b6b56bb03ea2dbf2126782b467`）与 `gh-run-16/artifact/`（artifact `fairlady-xnu-16`，仅 `logs/actions-fetch.log` 1,913 B SHA-256 `0ba2bd84…cbf99e` 与 `unixnu.lock` 625 B）；没有新 kernel.macho/payload，不绕过门禁、不推断实机。

## 6. 最新状态（2026-12-19 晚，run24 后静态审计）

- xnu-12377.121.6 + annibale 迁移已落地并通过 Actions run `50478888204`（run24，head `e5e3d46`）全部既有门禁：kernel.macho 21,120,600 B sha256 `b7e86b2977a9879d9ed454a399f2e6314e9496ed4b286932ba97dcad9ebb0165`，`loadable/runtime_qualified/instruction_relocation_complete=true`，`device_runtime_tested=false`，`apple_prelinked_kexts=0`、`prelink_used=false`。上文“尚未构建/运行 15 blocked”为历史记录，不代表当前状态。
- 静态审计发现原始 v19 payload 缺 `UniXNU.efi`/`DarwinBoot.efi`（新上游 payload 契约假设 loader 在 FV，而 v11 固件要求二者在 payload 卷）；已生成同内核的 **`v19/Mu-fairlady-payload-v19-v11compat.img`**（188,743,680 B，sha256 `d4ba051ee7dfc7f030ad5b9453c760715a61f42275d55f3ccf06d34de989ceef`）并更新 `v19/run-v19.ps1`。这是主机侧重打包，不是新内核构建；未实机运行。
- 显示审计确认 v19 只有 `GOP → boot_args.Video → vinfo/video_console → vc_fairlady_boot_logo` 与 `_boot_progress_panic`，**没有链接 `drivers/BootProgress/BootProgress.c` 或 `GopFramebuffer` IOService**；具体符号/RVA 与完整根缺口见 `docs/2026-12-19-v19-static-audit.zh.md`。
- 触控仍为静态准备：参考 `UniXNU-infiniti` 代码硬编码 infiniti 平台 MMIO/GPIO/SPMI 地址，缺 `SpmiV8.h`/`OriginalHidDeviceABI.h` 与 owner-data/keys 栈；移植阶段和门禁见 `docs/2026-12-19-touch-port-plan.zh.md`。
- 2026-12-19 实机与后续：v19 仅执行一次 RAM-only 诊断，照片只见 DarwinBoot handoff（video 0xFC300000/1216x2640/row 4864/32bpp）与旧 UniXNU 残帧，无 XNU 苹果标/进度/panic；设备回 Flyme 12.7 后只读 live 采集可读 `userdata->/dev/block/sda15` 与 `df`（477,027,372 KiB total / 271,613,828 used / 205,282,472 avail），但 uid 2000 无 root 导致 GPT/blockdev/sysfs 被拒（`gpt_entries=0`），未取得真实 LBA/UUID；`board.toml [userdata]` 已删除 sheng 占位并标 `unresolved-live-gpt-permission-denied`。v20 已加超早期 XNU framebuffer marker 代码/补丁/门禁（未构建未实机），详见 `docs/2026-12-19-v20-early-screen-static-audit.zh.md`；仍未写内置存储、未改厂商 PE32。恢复包核验与备份/回滚清单见 `docs/2026-12-19-ufs-dual-boot-plan.zh.md` §4–§8。
