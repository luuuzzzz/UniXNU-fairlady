# fairlady v18：正式根文件系统路线对照与配置草案（2026-12-19）

> 范围：按参考文档 `hackios-redmi-k90-ultra-warsaw/docs/2026-12-06-full-report.zh.md` 的正式根路线与 pinned UniXNU（`d9460ebbbf43dd7f21b0ef3f62e9437c35b2315c`）实现，给出 fairlady（OnePlus 15T / SM8850）的配置草案、资源清单、缺失项与并行准备结果。本文不把 v17 的 mockfs/exit(22) 探针当正式 userland；未实机验证的项一律标为“未实机/不推断”。

## 0. 结论与当前阶段

- 已把构建从 v17 的 `source_only=true` + mockfs/exit(22) 探针切换到**完整配置 prelink 路线**：`board.toml` 的 `[kernel].source_only=false`，新增 `[ipsw]` 与 `[kernel.prelink]`；`configs/fairlady_defconfig` 启用 prelinked bootstrap、trust cache runtime、NativeUfs、BootProgress 等；`.github/workflows/xnu.yml` 改为 `./unixnu build kernel payload` 完整构建并保留验证门禁。
- 同平台 `NativeUfs.cpp` 的 3 个板级补丁（power-on、SMMU window 1 MiB、HIBERN8 exit）已移植进 `patches/unixnu-source-kernel.patch`，本地 `./unixnu --prepare` 在全新缓存树上通过，`tests/SmmuTakeover.cpp` 编译运行 PASS；尚未在真机验证 UFS 访问。
- 标准用户态资源已整理为 `resources/fairlady-userland-resources.json`：只有 `KernelCache` 的 IM4P 与解压后 arm64 Mach-O 做了本机 SHA-256 核对；OS / SystemOS / trustcache / AppOS 等仅记录 BuildManifest 的 SHA-384 Digest，**尚未下载，`extracted_sha256` 仍为 null**。
- 显示（`AA616_P_7_A0020`，1216×2640）与触控（`synaptics-s3910`）的 DTB 事实已整理为 `resources/fairlady-display-touch-config.json`；驱动适配代码与固件面板资源仍缺，当前不启用会令构建失败或产生无依据结论的选项。
- 真实 APFS/UFS 根未挂载、未写内置 UFS、未改厂商 PE32；`dram_size=0x80000000` 与 `owned_memory_size=0x130000000` 仍是 sheng 参考值，`/memory/reg` 仍待真机/自有 UEFI 读取核对，不盲改。

## 1. 正式根方案对照（参考文档 vs fairlady）

| 正式根要素 | 参考文档 / pinned UniXNU 事实 | fairlady v18 草案 | 哪些复用 / 哪些 fairlady 专属待办 |
| --- | --- | --- | --- |
| 内核 prelink | `source_only=false` + `[kernel.prelink]`，由 `kits/NativePrelink/emit_prelink.py` 把 Apple 原始 kernelcache 的 kext 预链接进源码 XNU | `board.toml` 已设 `source_only = false`、`[kernel.prelink]`，使用 21H461 iPad7,1 kernelcache（SHA-256 `f18b4df8…69de7`，本机解压核对） | 复用 sheng 的 21H461 合格 31 个 prelink roots、slide `-0x1000000`、AMFI `early_security_init`；fairlady 专属：构建结果、实机根挂载证据 |
| APFS / HFS+ / AMFI / Apple kexts | K90 §2：APFS 可写根、dyld shared cache、AMFI/签名是正式 userland 的前置；UniXNU prelink 将 `com.apple.filesystems.apfs`、`com.apple.driver.AppleMobileFileIntegrity` 等作为 roots | kernelcache XML 已确认存在 APFS、HFS+、AMFI、CoreTrust、AppleImage4、IOStorageFamily 等 238 个 bundle；`[kernel.prelink].roots` 采用 sheng 的 31 项（含 APFS/AMFI，不含 HFS+） | 复用 sheng 合格 roots 列表；HFS+ 仅在 kernelcache 中确认存在，**尚未加入 roots，也尚未验证挂载**；需要时作为显式 fairlady 变更再启用 |
| 根卷/系统卷 | 正式路线使用 iPadOS `OS` + `Cryptex1,SystemOS` 原始 APFS 镜像，经 userdata SHNGROOT 窗口（`docs/concepts/userdata.md`）或等价块设备挂载；K90 报告另记录后期切换到 iOS 26 用户态并写入 userdata 分区 | `[userdata]` 仍是 sheng 平板占位 LBAs（`3094592..64007162`，4K LBA），未取得 fairlady 真实 GPT；未配置 `root_match_volume_uuid` | 复用 UniXNU SHNGROOT/UA 架构；fairlady 专属：核对真实 userdata/GPT、OS/SystemOS 卷 UUID 与 root matching、备份/回滚方案、用户明确确认后才可写 UFS |
| Data 卷 | K90 §3：Data 种子是独立 APFS 容器（参考 70 MiB，含 `/private/var` 目录树）；UniXNU 支持 dense `RAMDisk` 或 packed `PackedRAMDisk` + `--data-ramdisk` | 当前 `[payload]` 无 `data_ramdisk`，`[payload.adt]` 无 `packed_data_ramdisk` / `root_match_volume_uuid`；`kernel_args` 仍是 `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic` | 复用 UniXNU Data seed / `NativeRamBlock` 机制；fairlady 专属：生成/核对 Data seed UUID、APFS 树与 `--data-ramdisk` 接线，当前未做 |
| trustcache | K90 §2：dyld 共享缓存与签名/AMFI 路径要求 trust cache；UniXNU payload 支持 `trustcache.bundle` sidecar + ADT `TrustCache` 槽 | 仅从 BuildManifest 记录 `StaticTrustCache` / `Cryptex1,SystemTrustCache` 的 SHA-384 Digest；尚未下载/转换 bundle；`kernel_args` 未加 `amfi_get_out_of_my_way` | 复用 UniXNU trustcache bundle 格式；fairlady 专属：下载原始 trustcache、按工具生成 bundle、核对 SHA-256 后再安装 |
| userland / launchd | K90 §2：launchd 存活、核心守护进程、SpringBoard 是后续阶段；参考文档的 21H461 线与 iOS 26 线均依赖完整 Apple 用户态/共享缓存 | v17 仅验证 mockfs 下裸 `exit(22)` EL0 探针；v18 无 mockfs fixture，不含 launchd/dyld 用户态 | 复用参考报告的分阶段验收口径；fairlady 专属：完整用户态镜像资源、rootfs 校验与实机证据，全部尚未完成 |
| 构建/门禁 | pinned UniXNU：`./unixnu fetch ...`、`./unixnu build kernel payload`；保留 `test-upstream.py`、ADT 测试、panel/panic gate | `.github/workflows/xnu.yml` 已改为 full prelink 构建与验证；保留 `scripts/fetch-fairlady-binaries.py --verify`、`test-upstream.py`、`test-adt.py`、panic-entry 检查，不绕过 | 复用 UniXNU 构建/验证链；fairlady 专属：本 fork workflow 的 verification 段（检查 NativeUfs 补丁、APFS/AMFI 字符串、manifest 身份） |

## 2. `board.toml` 修改草案（已落地，可审阅）

实际 `board.toml` 关键变更：

```toml
"os_profile" = "ipados-17.7.11-21H461"

["kernel"]
"source_only" = false
"archives" = ["build-corecrypto-14.py", "build-corecrypto-14.py --namespace", "build-libpthread-kernel.py", "build-arm-platform.py"]
# 移除 v17 的 build-mockfs-fixture.py

["ipsw"]
"url" = "https://updates.cdn-apple.com/2025SpringFCS/fullrestores/122-77166/DCA6CFE8-90E9-4B92-880D-3DE171798E40/iPad_Pro_HFR_17.7.11_21H461_Restore.ipsw"
"product" = "iPad7,1"
"version" = "17.7.11"
"build" = "21H461"
"device_class" = "j120ap"
"chip_id" = 32785
"board_id" = 12
"fetch" = ["KernelCache"]
# 注意：未设置 ["ipsw"."sha256"]；BuildManifest 的 Digest 是 48 字节 SHA-384，
# 不是 ipsw.extract() 所比较的 extracted-file SHA-256；在真正下载组件前不填假 pin。

["kernel"."prelink"]
"tool" = "kits/NativePrelink/emit_prelink.py"
"kernel" = "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837.unstripped.noctf"
"kernelcache_sha256" = "f18b4df865405f2a287b84977d7aca745e056d656d9fc9df1662970ce2969de7"
"slide" = "-0x1000000"
"early_security_init" = "com.apple.driver.AppleMobileFileIntegrity=0xfffffff005ab4ae0"
"roots" = [ ... sheng 21H461 合格 31 项，含 com.apple.filesystems.apfs / com.apple.driver.AppleMobileFileIntegrity ... ]
```

未改项与缺失项：

- `[payload].dram_size = "0x80000000"`、`[payload.adt].owned_memory_size = "0x130000000"` 保持不变；本机 `/memory/reg` 两次只读尝试均 Permission denied，须真机 root 或自有 UEFI 读取，不盲改。
- `[userdata].first_lba = 3094592`、`last_lba = 64007162` 仍是 sheng 平板占位，不是 fairlady GPT。
- 未在 `[payload].kernel_args` 加入 `native-ufs-root=1`/`sheng-pmgr=2`/`-apfs_shared_datavolume`/`amfi_get_out_of_my_way=1` 等：当前 payload 尚无 `_sheng_pmgr_run` 与真实 UFS 读写方案，贸然加入会触发 `payload.py` 的原生根门禁或改变安全策略；待 UFS/root 与备份方案齐备再设计。
- 未设置 `root_match_volume_uuid`：OS 卷 UUID 需从真实下载/解析的 OS dmg 获得，不能猜。
- `[ipsw].fetch` 目前仅 `KernelCache`；后续加 `OS`、`Cryptex1,SystemOS`、trustcache 时按 `ipsw.extract` 的实际成员 basename 维护 sha256 pin。

## 3. `configs/fairlady_defconfig` 修改草案（已落地）

启用：

- `CONFIG_XNU_BUILD_ARCHIVES=y`
- `CONFIG_XNU_SOURCE_CORECRYPTO14=y`
- `CONFIG_XNU_SOURCE_PTHREAD=y`
- `CONFIG_XNU_ARM_DT_PLATFORM=y`
- `CONFIG_XNU_ARMCPU=y`
- `CONFIG_XNU_NATIVE_ARCH_TIMER=y`
- `CONFIG_XNU_NATIVE_PAN=y`
- `CONFIG_XNU_NATIVE_CS_HASH_CACHE=y`
- `CONFIG_XNU_DT_PANIC_REGION=y`
- `CONFIG_XNU_CRYPTO_BOOTSTRAP="prelinked"`
- `CONFIG_XNU_TRUST_CACHE_RUNTIME=y`
- `CONFIG_XNU_NATIVE_UFS=y`
- `CONFIG_XNU_BOOT_PROGRESS=y`
- `CONFIG_XNU_EARLY_BOOT_PROGRESS=y`

关闭/移除：

- `CONFIG_XNU_ARMVIRT_PLATFORM` 未设置
- `CONFIG_XNU_NATIVE_AES` 未设置
- `CONFIG_XNU_NATIVE_ADRENO` 未设置
- 已移除 `CONFIG_XNU_SOURCE_MOCKFS=y`（不再走 mockfs/exit(22) 探针）
- 未启用 `CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y`、`CONFIG_XNU_NATIVE_RAM_BLOCK=y`：前者缺 `build/native-legacy-display/libNativeLegacyDisplay.late.a` 与源码，后者仅评估不接线（见 §5）

缺失/待办：

- 未加入 `OWNER_*`/`VERIFIED_ROOT_*`/`SHENG_PMGR`/watchdog compat 等 infiniti 激进选项：它们依赖当前 fork 不存在的 archive/脚本（如 `build-fairlady-watchdog-compat.py`、`libVerifiedRootProbe.a`、`ShengPlatformPower.cpp`），不能直接照搬。
- HFS+ root 未加；如需小 HFS+ RAM 根或验证明确要求 HFS+，需显式把 `com.apple.filesystems.hfs.kext` 加入 `[kernel.prelink].roots` 并重新 prelink/验证。

## 4. `.github/workflows/xnu.yml` 修改草案（已落地）

流程（触发仍为 `workflow_dispatch`，分支 `bringup/m0-build-chain`）：

1. checkout fairlady 配置 + Mu-Silicium firmware framework + 放 fairlady 平台包 + seed SM8850 vendor drivers；
2. `./unixnu --prepare` 并跑 `scripts/test-upstream.py`；新增断言：`source_only=false`、`[kernel.prelink]` 存在、IPSW 为 17.7.11 / 21H461、defconfig 含 `CONFIG_XNU_CRYPTO_BOOTSTRAP="prelinked"`/`CONFIG_XNU_NATIVE_UFS=y`/`CONFIG_XNU_TRUST_CACHE_RUNTIME=y` 且不含 `CONFIG_XNU_SOURCE_MOCKFS=y`、archives 含 `build-arm-platform.py` 且不含 `build-mockfs-fixture.py`；
3. `scripts/fetch-fairlady-binaries.py --verify --uefi ../uefi` 保留；`test-adt.py`、DarwinBoot 的 test-adt、panic-entry 测试保留；
4. `./unixnu fetch xnu libplatform libdispatch AvailabilityVersions libpthread corecrypto-2023 IOStorageFamily`，更新 `unixnu.lock` 并 `cp` 到 `out/fairlady/unixnu.lock`；
5. `./unixnu build kernel payload -j 3`（full prelink 内核 + payload，日志写 `out/fairlady/logs/`）；
6. 验证门禁 `Verify full prelink configuration, NativeUfs patches and userland resources`：
   - prepared tree 的 `drivers/NativeUfs/NativeUfs.cpp` 含 `powerOnUfsController`、`uicHibern8Exit`、`DME_HIBERNATE_EXIT` 且无 `0xd0000`；`SmmuTakeover.h` 含 `0x100000` 且无 `0xd0000`；
   - AMFI NULL guard 补丁仍在；
   - `resources/fairlady-userland-resources.json` 的 IPSW 身份与 `board.toml` 一致，`KernelCache.decompressed_sha256` 与 `[kernel.prelink].kernelcache_sha256` 一致；manifest digest 长度 96（SHA-384），非 KernelCache 的 `extracted_sha256` 允许 null；反对把 SHA-384 塞入 `[ipsw.sha256]`；
   - `out/fairlady/kernel/kernel.macho` 为 thin arm64 Mach-O、>32 MiB，含 APFS、AMFI 与 NativeUfs 字符串标记；`prelink.log` 存在；
7. `Check the native panic argument path` 保留；
8. `Upload the kernel, payload and logs` 始终 `if: always()` 上传 `out/fairlady/kernel/**`、`payload/**`、`logs/**`、`unixnu.lock`；失败的原始日志会随 artifact 归档。

未改/缺失项：构建仍依赖 macOS runner 的 `/usr/bin/compression_tool` 解码 IPSW KernelCache；未跳过任何 verify 门禁；无 mockfs fixture 构建/验证步骤；未上传旧 `mockfs-fixture/**`。

## 5. 镜像资源清单与缺失项

机器可读清单：`resources/fairlady-userland-resources.json`（schema 1）。摘要如下（Digest 为 BuildManifest 的 SHA-384，不是 extracted SHA-256）：

| 组件 | IPSW 成员路径 | Manifest Digest（SHA-384 前 12 位） | 当前状态 |
| --- | --- | --- | --- |
| KernelCache | `kernelcache.release.ipad7` | `5eb98f5a4b53…` | **verified-on-vm**：im4p SHA-256 `13b97fa2…bf7b`，解压后 46,415,872 B SHA-256 `f18b4df8…69de7`，与 board pin 一致 |
| OS | `044-76040-038.dmg` | `d41b9ea8cbe5…` | missing-not-downloaded；extracted_sha256 = null |
| Cryptex1,SystemOS | `044-76034-038.dmg` | `2c3abe4f7980…` | missing-not-downloaded；extracted_sha256 = null |
| StaticTrustCache | `Firmware/044-76040-038.dmg.trustcache` | `6d78f5cde531…` | missing-not-downloaded |
| Cryptex1,SystemTrustCache | `Firmware/044-76034-038.dmg.trustcache` | `fa4b299c79db…` | missing-not-downloaded |
| Cryptex1,AppOS | `044-75188-038.dmg` | `093cbf2652c5…` | optional app cryptex，missing |
| Cryptex1,AppTrustCache | `Firmware/044-75188-038.dmg.trustcache` | `82fedf516b3b…` | optional，missing |
| Cryptex1,AppVolume | `044-75188-038.dmg.root_hash` | `4252d1598d03…` | optional，missing |
| DeviceTree | `Firmware/all_flash/DeviceTree.j120ap.im4p` | `91ae90f0aff0…` | reference-only（fairlady 必须保留自己的 DTB） |

fairlady 专属缺失：

1. **Data 卷种子**：APFS scratch/data 种子（UUID 与 board/root matching 对应），当前 `data_ramdisk`/`packed_data_ramdisk` 全空；
2. **真实 userdata/GPT 布局**：当前 `[userdata]` LBAs 是 sheng 占位；需只读读取 fairlady GPT/分区表后填入；
3. **OS/SystemOS/trustcache 实机挂载验证**：需先下载并计算 extracted SHA-256，生成 trustcache bundle、SHNGROOT/userdata 或 RAM 根镜像；
4. **完整备份/回滚方案**：任何真实 APFS/UFS 写操作前必备（GPT 头尾、关键小分区、原厂镜像与回读校验），当前未执行；
5. **root match UUID**：OS 卷 UUID 尚未从 OS dmg 解析，不猜。

IPSW 身份已核对：总大小 6,835,124,840 B；`ProductVersion=17.7.11`、`Build=21H461`、SupportedProductTypes 含 `iPad7,1`；Erase identity：`ApChipID=0x8011(32785)`、`ApBoardID=0x0c(12)`、`DeviceClass=j120ap`。KernelCache im4p 16,238,580 B（解压前）与解压后 46,415,872 B 均已本机核验；这是目前唯一实际下载的 IPSW 成员。

## 6. NativeUfs 三个板级补丁移植结果

来源：`ky554640/UniXNU-lafa`（SM8850）的三个 `wsl_install/patch-native-ufs-*.py`；目标：当前 fork cache tree `drivers/NativeUfs`。

| 补丁 | 内容（已核对常量来自 `GccUfs.h`/DTB） | 结果 |
| --- | --- | --- |
| power-on | GCC base `0x100000`、UFS HC `0x1d84000`/`0x3000`；`UFS_PHY GDSCR 0x77004` 清 bit0 SW_COLLAPSE、保留 bit11 RETAIN_FF，置 bit31 PWR_ON；AHB `0x77024` bit0、AXI `0x77018` bit0；UFS HCE `0x34` bit0；新增 `powerOnUfsController()` 并插入 `probe==15`/`hostBringUp power-on` 路径 | 已 apply；fresh `--prepare` 后存在 |
| SMMU window | `apps-smmu 0x15000000 size 0x100000`（fairlady DTB 核对）；NativeUfs/SmmuTakeover/tests 中 `0xd0000 → 0x100000`（NativeUfs.cpp 3 处 + header/test） | 已 apply；grep 确认无 `0xd0000`；`g++` 编译 `tests/SmmuTakeover.cpp` PASS |
| HIBERN8 exit | 新增 `uicHibern8Exit()`：等 HCS.UCRDY(bit3)、IS.UCCS(bit10)/IS.UHXS(bit5)，写 UICCMD `0x90=0x18`（DME_HIBERNATE_EXIT），要求 HCS.UPMCRS==PWR_LOCAL；插入 `probe==2`/`hostBringUp hibernate exit` | 已 apply；fresh `--prepare` 后存在 |

补丁 bundle：`patches/unixnu-source-kernel.patch` 221,684 B，SHA-256 `29d0ae9eaa79bb58dd5ef5233c0dc2017a8ce0c3a10ec8bcbccacb0fb54452ea`（50 sections）。注意：本地 cache 目录中旧目录 `upstream-d9460ebbbf43-ceab0f5f20e8` 曾用于取证且已被修改，不再作为干净上游；fresh cache 为 `upstream-d9460ebbbf43-29d0ae9eaa79`。

未验证/限制：仅编译与补丁应用验证，未上真机、未做 UFS 读写/挂载；`GccUfs.h` 未改；DTB 中 `ufshc@1d84000`、GCC `0x100000`、apps-smmu `0x15000000+0x100000`、stream iommu sid 0x60 与补丁常量吻合，但不能替代实机 UFS 证据。

## 7. 临时 RAM 根卷方案评估

### 7.1 现有机制（事实）

- pinned UniXNU 已有 `NativeRamBlock`（当前 defconfig **未启用** `CONFIG_XNU_NATIVE_RAM_BLOCK=y`，archives 未加 `RamBlock` 构建）与 payload Data ramdisk 通道：
  - 入口：`drivers/NativeRamBlock/NativeRamBlock.cpp` 读取 `/chosen/memory-map/RAMDisk` 或 `PackedRAMDisk`；两者同时存在会拒绝；
  - dense 限制：物理地址 4K 对齐、`bytes <= 0x80000000`、地址须在 `gPhysBase/gPhysSize` 内；packed `DBRDISK1` 可到逻辑 >2 GiB，但只保留非零页且依赖 persistent store（`isBig` direct 路径要求 store 已打开读写，或读 seed；写会等待/失败）；
  - DarwinBoot `RamdiskLayout()` 拒绝 packed 或 >256 MiB 的 initrd；v13-v17 的 `--ramdisk` 路径走 `rd=md0` + HFS+/mockfs fixture；
  - `board.toml` `[payload].size_mib = 180`；`payload.py` 的 FAT 容忍上限约为 `180 MiB * 0.95 ≈ 171 MiB`（含 kernel.macho、ADT、可选 trustcache、initrd）。v17 payload 为 188,743,680 B（180 MiB），当时 kernel.macho 21,553,512 B，payload 内已有约 160 MiB 余量；v18 prelink kernel 体积待本轮构建结果回填，不能先假设余量足够。
- `rd=md0` 与 `root-matching` 两条根选择路径都在上游文档/代码中有依据：
  - `docs/zh/reference/boot-arguments.md` 与 v13 实机：`rd=md0` 取 `/chosen/memory-map/RAMDisk`，`mdevadd()` 创建内存盘；v13 用空 HFS+ 4 MiB 已选中 md0，但因 source-only 无 HFS+/APFS 未挂载；
  - `NativeRamBlock` 启动后注册 IOBlockStorageDevice，分区方案会解析盘上的 APFS/HFS+ 并发布 IOMedia；`docs/concepts/userdata.md` 说明 `/chosen/root-matching` 用 IOMedia UUID 选择根卷，ADT 由 `[payload.adt].root_match_volume_uuid` 生成。

### 7.2 可行性与限制

- **作为正式 iPadOS 根：不可行**。参考正式路线需要 `OS` + `Cryptex1,SystemOS`（多 GiB 的 Apple APFS 系统/系统卷）以及 dyld shared cache/trustcache/Data 卷；这些内容无法塞进 180 MiB payload 的 initrd/Data 种子，且当前也没有下载这些 dmg，更没有 fairlady 自己的 root/data UUID 与备份方案。
- **作为临时最小根（只挂一个很小的自建 APFS/HFS+ 根来验证 VFS/mountroot）**：技术上可行但只属于小型探针，与用户“停止小型探针、走正式路线”的要求冲突，且需要同时满足：
  1. 启用 `CONFIG_XNU_NATIVE_RAM_BLOCK=y` 并把 `build-arm-platform.py` 的 RamBlock 构建/ABI 检查链路接入 archives（当前 scripts/native-ufs-storage-abi.json 等只在 infiniti 分支中存在，当前 fork 需要先移植）；
  2. 把 `com.apple.filesystems.hfs.kext` 加入 prelink roots（若用 HFS+）或用 APFS 工具制作 APFS 根，并完成 `NativeRamBlock`/md0 根挂载；
  3. 生成 4K 对齐镜像，确保 `kernel.macho + root image + ADT + trustcache` 总量低于 payload 上限（180 MiB 的 95% 约为 171 MiB；若 prelink kernel 体积超过余量，需扩 payload 到 180 MiB 以上或减镜像，但无法解决完整 iOS 根体积问题）；
  4. 仍需要 userland 才能继续到 launchd；仅有空根只能证明 mountroot，不是正式 userland。
- **建议**：临时 RAM 根不接入 v18 构建；主线保持正式 prelink + APFS/UFS 根资源准备。若后续 UFS 路线被阻塞，可只用 RAM 根验证“prelinked APFS/HFS+ 能挂根”的单一变量，但必须先记录为诊断，不计正式验收，且不替代 OS/SystemOS/Data/trustcache 的真实资源准备。

## 8. 显示配置准备（面板 AA616_P_7_A0020，1216×2640）

机器可读事实：`resources/fairlady-display-touch-config.json` 的 `display` 段。核心 DTB 事实（`kaanapali-oneplus-fairlady.dtb`，SHA-256 `7c81fe7f…6941`）：

- 节点：`/soc/qcom,mdss_mdp@9800000/qcom,mdss_dsi_panel_AA616_P_7_A0020_dsc_cmd`；面板名 `AA616 P 7 A0020 dsc cmd mode panel`，vendor `A0020`，manufacture `P_7`，`dsi_cmd_mode`，bpp 30，4 lanes（ctrl/phy num 0），物理尺寸 0x47×0x9d，宽 1216（0x4c0）、高 2640（0xa50）；
- DSC：`compression-mode=dsc`，version 0x12，encoders 2，slice 608×20，slice-per-pkt 2，10 bpc / 8 bpp，lm-split 608/608；
- 时序：`timing@sdc_fhd_165` (165 Hz, 1,370,000,000 Hz)、`144` (144 Hz, 1,370,000,000 Hz)、`120` (120 Hz, 1,107,000,000 Hz)、`90` (90 Hz, 1,107,000,000 Hz)、`60` (60 Hz, 1,107,000,000 Hz)；均 1216×2640，h-front 44/h-back 16/h-pulse 16，v-back 24/v-front 88/v-pulse 2；
- 控制：reset sequence `[1,2,0,5,1,25]`，reset GPIO phandle 0x30 pin 0xab，TE GPIO 0x30 pin 0x56，panel-gpio2 phandle 0x6f9 pin 4，panel-reset-position 2；上电序列原始字节 `1 vddio 3 vdd 3 gpio2 3 vci 10`，下电 `1 vci 3 vdd 3 gpio2 3 vddio 3`；背光 DCS min 1 / max 0xffe，normal max 0xdbb，default 0x666；
- UEFI framebuffer：`fairladyPkg` 的 `PcdFrameBufferWidth=1216`、`Height=2640`、`ColorDepth=32`，pitch 4864 B，整帧 12,840,960 B；`Display_Reserved` 0xFC800000+0x02B00000 与 xbl_config 一致；真机 Android cmdline 也报 `qcom,mdss_dsi_panel_AA616_P_7_A0020_dsc_cmd`，与 DTB 一致。

配置草案与缺失：

- `board.toml`：`[bootimg].dtb = build/fairlady/fairlady.dtb`（已指向包含该面板节点的 fairlady DTB）；v18 暂不添加任何显示 boot-arg。
- `fairlady_defconfig`：现有 `CONFIG_XNU_NATIVE_PAN=y` 保留（v17 屏幕已能由 UEFI GOP/BootProgress 显示文字/panic，说明该阶段文字输出可用）；**不要现在设置 `CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y`**——它会要求 `build/native-legacy-display/libNativeLegacyDisplay.late.a` 及匹配 `build-report.json`/source hashes，当前 fork 无该源码与构建脚本，会直接失败。
- 复用参考：`UniXNU-infiniti` 的 `drivers/Display/FairladyDisplay.cpp`、`scripts/build-fairlady-display.py`、`drivers/Display/README.md`、`LegacyABI.template.h`；上游 `drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp`、`NativeGOPPresenter.cpp`。脚本要求 `XNU_DISPLAY_REFERENCE` 指向匹配 `candidate_sha256` 的 prelink，且核对 `IOMobileGraphicsFamily` 原 executable SHA-256 `2e044ee68c1650397e1435234ca6459206262e4c7ed709cb7131c6f664f9bd9b`；这些资源当前未移植/未生成。
- fairlady 专属缺失：适配源码与 archive recipe；显示 reference prelink；`board.toml` archive 项与 source-hash gate；固件 `RawFiles` 面板 XML（`RAW.inc` 当前只有 AD296/AA601/AC180，未见 AA616）；真机 IOMFB/UI 帧证据。当前唯一实机证据仍是 GOP 文本/BootProgress，不能声称 UI 显示已通过。

## 9. 触控配置准备（synaptics-s3910）

机器可读事实：`resources/fairlady-display-touch-config.json` 的 `touch` 段。DTB 节点 `/soc/synaptics@0`（`status=okay`）：

- `compatible="synaptics-tcm"`、`device,chip_name="synaptics-s3910"`、`device,id=0`、`device,resolution=[0x4c0,0xa50]`（1216×2640）；
- `spi,cs_active=0`、`create_with_power_on_support` 存在；
- `interrupt-parent=0x30`，`interrupts=[0x9e,0x2008]`，`irq-gpio=[0x30,0x9e,0x2008]`；
- `power,vddi-supply=0x43f`，`power,vddi_volt=[0x1b7740,0x1b7740]`（1.8V ×2）；`device,attached_bus=0x74f`；
- pinctrl 0..4 = `0x74a 0x74b`、`0x74b`、`0x74c`、`0x74d`、`0x74e`；名称为 `default`、`ts_reset_active`、`ts_reset_idle`、`ts_avdd_on`、`ts_avdd_off`。

配置草案与缺失：

- `board.toml`：不新增上游不存在的 touch 键；暂不加入 `fairlady-touch=1` boot-arg（当前 fork 无解析该 boot-arg 的驱动，加了也不会生效）。
- `fairlady_defconfig`：当前 fork 无触控 Kconfig 符号，暂不加入；接入驱动后提供 archive/source gate，再按参考实现启用。
- 复用参考：`UniXNU-infiniti` 的 `patches/run160/FairladyTouch.cpp`、`TouchPlatform.h`、`TouchStart.cpp`，以及其 `patches/run160/upstream/S3910.c/.h`、`GeniSpi.c/.h`；上游 generic `NativeGeniSpi` 子模块存在，但未集成 fairlady 的 S3910 协议驱动。
- fairlady 专属缺失：把参考驱动源码移植成当前 fork 可构建的 archive/package；参考 `TouchStart.cpp` 等待 `native_owner_data_stage==4` 与 `fairlady_keys_stage==5`（来自 infiniti 的 owner-data/keys 分支，当前 fork 没有），必须适配启动依赖而不是照搬；SPMI/vddi regulator phandle 0x43f、reset/IRQ/pinctrl phandle 需板级运行时绑定；完成真机坐标验证前不声称触控通过。

## 10. v18 构建与后续门禁

- 提交：`379247ff6a53b14ba8919b6221322711a294c86e`（配置/补丁/manifest）与 `e7a9c067ff645ac20ace2dc920abbe3e96d70d8b`（文档/显示触控清单/收紧门禁），均已推到 `fork/bringup/m0-build-chain`。
- Actions 结果：workflow `xnu.yml` run `50462017859`（commit `e7a9c06`）**success**，artifact `fairlady-xnu-14`（id 17300440013，zip 24,496,917 B），已下载到 `gh-run-14/` 并打包 `v18/`。
  - `kernel.macho`：54,079,488 B，SHA-256 `4028470da5b4f4c74746c306ed4b61a77e265cd6b9f9ec08bbd400c75dc39703`；report：30 个组件 + 1 codeless、7 个 kernel interfaces、69,294 bindings、119 extents、260,779 pc-relative encodings preserved；`early_security_initializers=["com.apple.driver.AppleMobileFileIntegrity"]`，`images_modified=false`、`source_inputs_modified=false`。
  - `payload.img`：188,743,680 B（180 MiB），SHA-256 `300b85449c9f85f4a923811d1021b49dff0e066b761ef12f8bc0846f49580d9b`；kernel_args `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic`；`trust_cache_sha256=null`、`data_ramdisk_sha256=null`；已复制为 `v18/Mu-fairlady-payload-v18.img`。
  - `unixnu.lock` SHA-256 `d0af551f1a9dcc900659cd175178c714ebbe243da03b94169cabef055a9e09a9`；`prelink.log` 文本为 `Experimental candidate: 54079488 bytes; executable bytes unchanged; runtime unqualified`。
- **必须保留的限定**：`kernel.json` 自报 `runtime_qualified=false`、`abi_qualified=false`、`loadable=false`、`register_dataflow_qualified=false`、`instruction_relocation_complete=false`；因此只能记录“完整配置 prelink 内核与 180 MiB payload 构建成功”，不能据此声称可在真机挂载 APFS/进入 launchd，也不能称为正式验收成果。所有失败门禁/Actions 日志原样归档（本次 success 日志在 `gh-run-14/logs/`），没有绕过 verify。
- 保留门禁：`test-upstream.py` 6/6 本地通过；fresh `./unixnu --prepare` rc=0；Actions 的 `Verify full prelink configuration, NativeUfs patches and userland resources`、`Check the native panic argument path`、`fetch-fairlady-binaries.py --verify`、ADT 相关测试全部保留并通过，不跳过。
- 未实机前不推断：本轮未对真机执行任何 fastboot flash/boot/erase/UFS 写操作；v18 执行前只读检查 Windows 主机 `adb devices -l` 与 `fastboot devices` 均为空（设备不在 Android adb 或 bootloader fastboot），因此 v18 实机未执行；已准备 `v18/run-v18.ps1`（v11 `Mu-fairlady.img` `fastboot boot` → wait `fairlady-uefi` → `fastboot stage` v18 payload → `fastboot oem ramdisk` → 定时抓屏/日志，脚本内置 firmware/payload SHA-256 校验，无 flash/erase/UFS 写）与 `v18/REAL_DEVICE_RECORD_TEMPLATE.txt`。v17 的 EL0 结论仍只对应 mockfs 最小探针；v18 目前只记录完整配置构建与 180 MiB payload 封装成功，待用户把设备重启/接入后走已验证流程并记录实机观察。