# fairlady source-only 根文件系统缺口与 mockfs 诊断配置

> 结论：v13-diag 的 `rd=md0`、`RAMDisk property probe=1`、`root device selected md0` 已正确；停在 `bsd_init: vfs_mountroot → IOFindBSDRoot` 循环不是 RAMDisk/ADT/参数问题，而是 **source-only XNU 没有任何具备 `vfc_mountroot` 的文件系统驱动**。
>
> fairlady 当前仍是 `[kernel] source_only = true`（无 `[kernel.prelink]`）：XNU 源码会编译，但不会带 Apple 预链接 kext，因此没有 `com.apple.filesystems.apfs`（APFS）也没有 HFS+。本仓已在 `configs/fairlady_defconfig` 开启 `CONFIG_XNU_SOURCE_MOCKFS=y`，并在 `board.toml` 的 `[kernel].archives` 加入 `build-mockfs-fixture.py`，作为后续 Mac/CI 构建 source-only 诊断内核时的**最小可挂载根文件系统**。
>
> v15 由 GitHub Actions `xnu.yml` run 9（50441028813，commit 2a231ce）产出 fairlady source-only + mockfs + AMFI NULL guard 内核（`kernel.macho` 21,553,512 B sha256 `cc5f85fa…02f3`，含 `_mockfs_vfsops`/`_mockfs_mountroot` 及 AMFI guard 标记），已打包 `v15/Mu-fairlady-payload-v15.img`（33,554,432 B sha256 `c07e0507…ef879`，manifest `v15/v15-manifest.json`，仅作 mockfs 早期诊断、不计正式验收）。v14 实机已越过 `vfs_mountroot`/`IOFindBSDRoot` 但停在 `_accelerate_entitlement_queries`（`_amfi=NULL`）；v15 已于 2026-12-19 实机：越过 v14 的 `_accelerate_entitlement_queries` data abort 并达到 `[XNU] exec_process_signature accepted`（`v15/v15_result.txt`）；照片无 panic，但内核交接后无 oem log/串口、无 launchd 用户态输出或界面，不能确认 launchd 用户态运行，仍为 mockfs 早期诊断、不计正式验收。

## 1. `source_only=true` 到底跳过了什么

依据 pinned upstream `UniXNU/UniXNU` @ `d9460ebbbf43dd7f21b0ef3f62e9437c35b2315c`（上游检出）：

- `scripts/unixnu/kernel.py:107` `export_source()` 输出源 XNU 可执行文件；第 110 行明确拒绝 `source_only` 与 `[kernel.prelink]` 同时使用；第 127 行日志文案为：
  `kernel: <output> (source only; no prelinked Apple drivers or root filesystem)`。
- `docs/building.md:71`：`source_only` publishes the source XNU executable and skips the kernelcache prelink ... **This builds no root filesystem or Apple device drivers.**
- `scripts/unixnu/kernel.py` 仍会读取 defconfig、编译 XNU 源码树并链接 `XNU_SOURCE_*`/archive 项；所以 `CONFIG_XNU_SOURCE_MOCKFS=y` 这种**源码内**文件系统不会被 `source_only` 排除。被跳过的是 `kernel.prelink()` 及其 Apple kernelcache kext（APFS、HFS+、AppleMobileFileIntegrity 等）。
- lafa release 内核（21,535,120 B，sha256 `8676d59b…a598`，commit `f7ec5c6d…`）的 Mach-O 符号表核对：
  - 无 `_mockfs_vfsops`、无 `_hfs_vfsops`、无 `_apfs_vfsops`；
  - 只有 XNU 源码里的 `_native_apfs_load_*`/`_native_apfs_*` 离线探测全局符号和字符串 `com.apple.filesystems.apfs`（这是 `offline-component-load-probes.patch` 的探针引用，不是 APFS 驱动）；
  - `__PRELINK_*` 段 vmsize 为 0（source-only，无预链接 kext）。
- 对照 fairlady 与 lafa 原 defconfig：两边此前 14 条 `CONFIG_XNU_*` 完全同构（仅首行注释不同），都**没有** `CONFIG_XNU_SOURCE_MOCKFS=y`。

## 2. `scratch-data.img` 与 md0 的真实契约

- v13 `scratch-data.img`（4,194,304 B，sha256 `caca1049a821402439becd54f5ff0ee47e50807dd569d35d64bef679abcdc101`）实际是标准 **HFS+**：
  - 1024 字节处签名 `H+`；`block_size=4096`、`total_blocks=1024`、非日志卷名 `FairladyRoot`；`fsck.hfsplus -n` OK；卷内只有空根目录；
  - 空 HFS+ 卷本身没有 `sbin/launchd` 或其它 userland，即使有 HFS+ mountroot 也只能挂空根，无法进入 launchd。
- DarwinBoot 侧（`drivers/DarwinBoot/DarwinBootPkg/Driver/DarwinBoot.c`）：
  - 解析 `unixnu.toml` 的 `initrd` 得到 `Request->Ramdisk`；ADT 必须有 16 字节全零 `/chosen/memory-map/RAMDisk` 占位；
  - `RamdiskLayout()` 只拒绝 packed `DBRDISK1` 或 >256 MiB；dense 输入拷贝到 owned memory 后把实际 `(address, size)` 写入 ADT `RAMDisk` 槽；本仓 `tools/build-fairlady-payload.py` 当前按 4 KiB 对齐校验 dense HFS+/APFS/raw，并对 mockfs Mach-O 放宽为提示。
- XNU 侧（Apple XNU `iokit/bsddev/IOKitBSDInit.cpp` `IOFindBSDRoot`）：
  - `args` 含 `rd=md0`（v13 `unixnu.toml` 为 `rd=md0 -v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic`）时，`di_root_ramfile` 直接取 `/chosen/memory-map/RAMDisk`，`mdevadd()` 创建内存块设备 `md0` 并 `bdevvp("md0")`；这就是 v13 的 `root device selected md0`；
  - 该路径不依赖 IOMedia `Content=Apple_HFS` 匹配（`Content` 匹配只用于没有 boot-arg 时按 IOMedia 找候选根设备）。所以 `rd=md0`/`rootdev=md0` 均已正确，没有任何额外的 `unixnu.toml`/ADT 根参数能在运行时补上缺失的驱动。
- 失败点在 `bsd/vfs/vfs_subr.c` `vfs_mountroot()`：
  - 它遍历 `vfsconf`（`bsd/vfs/vfs_conf.c`），对每个文件系统检查 `vfc_mountroot`（如 `mockfs_mountroot`）或 `VFC_VFSCANMOUNTROOT`；
  - source-only lafa 中 `vfsconf` 没有任何启用 `vfc_mountroot` 的文件系统：HFS+/APFS 驱动不存在；mockfs 因 `MOCKFS=0` 未编入 `vfs_conf.o`；
  - 因此 `vfs_mountroot()` 返回 `ENODEV`，`bsd_init` 反复 `calling setconf → vfs_mountroot → IOFindBSDRoot`，与实测循环完全吻合。

## 3. 上游 UniXNU 的标准根挂载方案（不猜）

### 3.1 生产 iOS/iPadOS 根：预链接 APFS + 原始 volume/Data seed

- `kernel.prelink` 会把原始 kernelcache 的 Apple kext（如 `com.apple.filesystems.apfs`、`com.apple.iokit.IOStorageFamily` 等）与 source XNU 预链接；`source_only=false` 时才会走 `kernel.prelink()`。
- `payload.py` 的 `--data-ramdisk` / `--packed-data-ramdisk` 分别生成 ADT `RAMDisk` / `PackedRAMDisk`，配套 `root_match_volume_uuid`、原始 OS/SystemOS 卷/用户数据、trust cache。`docs/devices/sheng.md` 的 payload 样例即 `[kernel.prelink].roots` 含 `com.apple.filesystems.apfs`，ADT 设 `root_match_volume_uuid`，并带 `PackedRAMDisk` Data seed。
- fairlady 目前没有 `kernel.prelink`、没有配套 iPadOS/iOS kernelcache/原始卷、`board.toml` `[kernel]` 无 `prelink`，且 `source_only=true`；因此**不能**按生产 APFS 路线启动，正式 fairlady 内核前置条件仍包括：完整 Xcode 的 Mac（或他人代跑 Actions）产出 `kernel.macho`，以及后续补齐 prelink/APFS/原始根卷配置。

### 3.2 source-only 早期诊断最小根：in-tree mockfs

- 上游 `patches/xnu/mockfs-*.patch` 已打进 XNU 源码；构建开关在 `scripts/build-xnu-4k-baseline.sh:222-238`：
  - `MOCKFS_MODE=${XNU_SOURCE_MOCKFS:-0}`；
  - 开启时强制要求 `XNU_ARMCPU=1` 且 `XNU_SOURCE_PTHREAD=1`（否则报错）；
  - 对 `vfs_conf.o` 追加 `-DMOCKFS=1`，链接时 `-Wl,-force_load,$ROOT/build/mockfs-fixture/libmockfs_fixture.a`；
  - `CONFIG_XNU_SOURCE_MOCKFS=y` 由 `unixnu` 生成器映射到 `XNU_SOURCE_MOCKFS=1`；archive 由 `build-mockfs-fixture.py` 编译 `bsd/miscfs/mockfs` 源码（需要 xcrun/clang/arm64 SDK，必须在 Mac/CI）。
- Apple XNU `bsd/vfs/vfs_conf.c` 在 `MOCKFS` 下把 `mockfs` 放在 `vfstbl` 末尾，`vfc_mountroot = mockfs_mountroot`；`bsd/miscfs/mockfs/mockfs_vfsops.c` 的 `mockfs_mountroot()` 用 `buf_meta_bread(rvp, 0, 4096)` 读取根块设备，**不解析 HFS+/APFS**，只要根设备是 `md0` 就创建 `mockfs` 根并返回成功。
- UniXNU `patches/xnu/mockfs-test-file.patch` 给 `mockfs` 增加两种根内容：
  1. **legacy 单 Mach-O**：整个 `md0` 就是 `/sbin/launchd` 可执行文件（`file_fsnode->size` 取自 `mp->mnt_devvp->v_specinfo->si_devsize`，即整个 `md0` 设备大小；不含 `N4KROOT` 魔数时走此 legacy 分支）；上游 `scripts/build-native-user-fixture.py` 默认生成 `launchd.macho`（ARM64 静态 Darwin EL0/SVC fixture，`codesign --sign -` 签名，并生成 `trustcache.bundle`/`trustcache.json`）。
  2. **`N4KROOT` 两文件容器**（`build-native-user-fixture.py --probe-file ...` 生成 `root.img`）：4 KiB 块内 `<8sII4Q` 头 `N4KROOT\0`、version=1、count=2、launchd_offset=4096、launchd_size、test_offset（4K 对齐）、test_size；容器内含 `/sbin/launchd`（own fixture）与 `/probe.bin`，总量 ≤32 MiB。mockfs 检查 `N4KROOT` 头后为 `/sbin/launchd` 建 file fsnode，并按 offset/size 建 `/probe.bin`；否则走 legacy 单 Mach-O。
- 上游启动契约（`scripts/probe-darwinboot-xnu.py --native-user`）：
  - payload `Payloads/launchd.macho`（或 `root.img`）；
  - `unixnu.toml` entry 加 `initrd = "Payloads/launchd.macho"`，`args` 加 `rd=md0`；
  - ADT 由 `make-dt.py --ramdisk` 生成 16 字节全零 `RAMDisk` 槽；如提供 trust cache，则同时有 `TrustCache` 槽并把 `kernel.macho.trustcache` 放在 `Payloads/`（`make-fairlady-adt.py --trust-cache` 已有该槽生成能力；`amfi-only-platform-code=1`/`amfi-allows-trust-cache-load=1` 已在 fairlady ADT 模板中）；
  - 这套 `mockfs` 是**诊断用最小可执行根，不是生产根**，不替代 APFS。

### 3.3 HFS+ ramdisk

- Apple 开源 XNU 源码树不含 HFS+ 文件系统驱动（iOS 也不使用 HFS+ 作为根）；上游 UniXNU 没有 HFS+ mountroot 方案。`scratch-data.img` 的 HFS+ 格式本身没有错，但在 source-only + 无 Apple kext 条件下不可挂载；不建议 fairlady 走 HFS+ 根路线。

## 4. fairlady 已采用的配置（本轮）

- `configs/fairlady_defconfig`：新增
  `CONFIG_XNU_SOURCE_MOCKFS=y`（前置 `CONFIG_XNU_ARMCPU=y`、`CONFIG_XNU_SOURCE_PTHREAD=y` 已存在）。
- `board.toml` `[kernel]`：`archives` 追加 `"build-mockfs-fixture.py"`；保留 `source_only = true` 与无 `[kernel.prelink]`（正式 APFS 的前置条件不变）。
- `scripts/test-upstream.py`：断言 `CONFIG_XNU_SOURCE_MOCKFS=y`、`CONFIG_XNU_ARMCPU=y`、`CONFIG_XNU_SOURCE_PTHREAD=y` 与 `build-mockfs-fixture.py` 均在位。
- `.github/workflows/xnu.yml` 与 `tools/build-fairlady-xnu-macos.sh`：在 `test-upstream.py` 后同步加入上述根文件系统配置断言；保留 `fetch-fairlady-binaries.py --verify` 门禁、Mu-Silicium 检出/overlay/seed 与既有构建命令顺序。
- `tools/build-fairlady-payload.py`：`check_ramdisk` 新增 `N4KROOT` 与 legacy mockfs Mach-O 识别（Mach-O 不强制输入文件 4 KiB 对齐，DarwinBoot 仍会把 `md0` 分配向上对齐到页）。

## 5. v14 正式 source-only + mockfs 构建结果（Actions run 7）与后续实机

1. **已完成（Actions，非本机 Mac）**：`luuuzzzz/UniXNU-fairlady` 的 `.github/workflows/xnu.yml` run_number 7 / run ID 50357371284（head `d7f67c79fd08f804c427d10f30e0dee3645cd61d`）在 `macos-15-intel` 上全步骤成功，verify 门禁未被绕过。artifact `fairlady-xnu-7` 含：
   - `kernel/kernel.macho` 21,553,400 B，sha256 `86064b5a9fca0d3232c843c697f6075445dce44b07f0665ec50f5e514beaad0b`，Mach-O arm64，280,171 symbols，含 `_mockfs_vfsops`/`_mockfs_mountroot`/`_mockfs_vnodeop_opv_desc`（85 个 mockfs 符号），无 `_hfs_vfsops`/`_apfs_vfsops`（source_only 预期），日志确认 `(source only; no prelinked Apple drivers or root filesystem)`；`unixnu.lock` 锁定 xnu `d8b80295118ef25ac3a784134bcf95cd8e88109f`。
   - `mockfs-fixture/launchd.macho` 51,504 B，sha256 `8e6cb80348e018c780e3a8b71bed6015e80e932b23be378bfcdd67846277b9a0`（legacy single-file mockfs Mach-O）；同目录含 `launchd-static.macho`、`trustcache.bundle`、`trustcache.json`、`addresses.json`、`user.o`；未生成 `root.img`（未传 `--probe-file`）。
   - 构建期 Workflow 修复记录：run 4 prepare 因上游 `drivers/NativeMetal` pin `6dcd4cbb…` 不在 `UniXNU/NativeMetal` 当前历史而失败（该 commit 实际位于 `UniXNU/AdrenoMetal`；`unixnu` 仅在临时树把该 submodule URL 重定向到 AdrenoMetal 并精确检出原 pin，commit `6cbd24d`）；run 6 因缺 `llvm-objdump` 失败（commit `d7f67c7` 启用 runner 预装 keg-only `llvm@18`）；Intel 无 Homebrew bottles 导致 run 5 取消（commit `6cc0478` 跳过预装 cmake/ninja，仅补编 unifdef/mtools）。失败原文见 porting.toml。
2. **已完成（v14 打包）**：隔离 `v14/payload-root`，`unixnu.toml` 写入 `initrd = "Payloads/launchd.macho"`、`args = "rd=md0 -v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic"`，用 `tools/build-fairlady-payload.py --ramdisk gh-run-7/mockfs-fixture/launchd.macho --ramdisk-name launchd.macho` 生成：
   - `v14/Mu-fairlady-payload-v14.img` 33,554,432 B，sha256 `e04038c930857d0f9e1a85d26216b6e70db94af3049b06ec9a284cc199a5dc05`；manifest `v14/v14-manifest.json` sha256 `9333886e1a542fb13477ca2288c84766030634c228acac1c5dd3a2c4cd4983ed`。
   - ADT 11,308 B sha256 `32b7ca93babaf0e898b4bed793032329d713700d582d6d811a8e7e890d65453a`，`RAMDisk=16 zero bytes`、`vmm-present=1`、`kernel-ctrr-to-be-enabled=0`；`unixnu.toml` sha256 `7ca83630…0d0f`；`SHA256SUMS.txt` 6/6 PASS；容量 32 MiB ≤ fastboot 256 MiB / board 180 MiB。
   - 本 payload 未安装可选 `kernel.macho.trustcache` sidecar；如实机出现 AMFI 拒绝，再补 sidecar 与 ADT `TrustCache` 槽（当前 `build-fairlady-payload.py` 尚未接 `--trust-cache`）。
3. **待实机（未执行前不推断）**：仍用 v11 `Mu-fairlady.img`（sha256 `91974f65…c494`）走 `boot → stage → oem ramdisk`，先确认 `fastboot devices` 出现 `fairlady-uefi`；记录 payload 大小/SHA-256、oem log 全文、OEM screenshot、是否越过 `vfs_mountroot`/`IOFindBSDRoot`、是否进入 launchd/early userland、新 panic/最后一行与 X0–X7 分流；模板见 `v14/REAL_DEVICE_RECORD_TEMPLATE.txt`。
4. **正式根仍未完成**：`[kernel] source_only = true` 保留（无 `[kernel.prelink]`），APFS/HFS+ Apple kext 均未预链接；生产 iOS 根仍需 `[kernel.prelink]` + 原始 kernelcache/OS/SystemOS/Data/APFS Data seed + trustcache + `root_match_volume_uuid`。macOS 正式构建脚本与文档继续保留，可在任意完整 Xcode 的 Mac 上作为 Actions 等价物复跑。
5. `dram_size=0x80000000` / `owned_memory_size=0x130000000` 仍未核对（真机 adb 读 `/proc/device-tree/memory/reg` Permission denied）；不写 UFS、不改厂商 PE32、不用假文件/Android 内核。

## 6. v14→v15 AMFI NULL 诊断修复（2026-12-19）

- v14 实机结果把失败分支从 `X7-root-mount` 推进到 `X7-AMFI`：`vfs_mountroot`/`IOFindBSDRoot` 已越过，`bsd_init` 完成并进入 `exec_load_machfile`，在 `_accelerate_entitlement_queries+0x1c` 发生 `ldr x8,[x8,#0x1a0]` 数据中止（`_amfi=NULL`，`FAR=0x1a0`，`ESR=0x96000007`）；这是 source-only 缺 prelinked AMFI kext 的后果，不是根挂载/内存/ADT 失败，也不是 lafa 内核失败证据。
- 静态核对与最小修复：`accelerate_entitlement_queries()` 在 `amfi==NULL` 时提前 `return 0`（打印 `CODE SIGNING: AMFI bridge absent, skipping entitlement acceleration`），`ubc_cs_blob_add()` 保持成功语义与 `*ret_blob` 输出约定（错误路径 `ret_blob` 仍为 NULL，成功才发布 `blob_ro`，EAGAIN 仍转换为已存在 blob 成功）；同时保护 `cs_blob_cleanup`/`csblob_invalidate_flags` 与 task entitlement 查询入口，避免二次空指针。
- 配置保持 `CONFIG_XNU_SOURCE_MOCKFS=y`，新增 XNU 补丁并加入 `build-xnu-4k-baseline.sh` LATE_PATCH；`xnu.yml`/`test-upstream.py`/macOS 脚本均新增 AMFI guard 断言；macOS 脚本同时补 `build-native-user-fixture.py` 与 `mockfs-fixture` 拷贝步骤，待 Mac 环境可复跑正式构建。
- v14 未安装 trustcache sidecar 不是 panic 触发原因：`launchd.macho` 自带 adhoc `LC_CODE_SIGNATURE`，进入 `ubc_cs_blob_add` 即会走 entitlement 加速；且 trustcache 查询依赖 `amfi->TrustCache`，在 `_amfi==NULL` 下不能替代 AMFI bridge。
- v15 产物与 Actions run 8 失败日志已写入 `porting.toml`；实机仍按 v11 `Mu-fairlady.img` boot → 等 `fairlady-uefi` → `stage Mu-fairlady-payload-v15.img` → `oem ramdisk`，未取得实际输出前不推断。

## 7. v15 实机结果（2026-12-19，mockfs 早期诊断）

- v15（run 9 source-only + mockfs + AMFI NULL guard，payload `v15/Mu-fairlady-payload-v15.img` 33,554,432 B sha256 `c07e0507…ef879`）经 v11 固件 `fastboot boot → fairlady-uefi（27.3 s）→ stage（1.171 s）→ oem ramdisk（0.035 s）` 实机运行；无 flash/erase/format/UFS 写、未改厂商 PE32。
- 主机 oem log 7 份（502 B sha256 `5c158083…5a4`）仅到 `DARWINBOOT: loader v2 installed EL1`；OEM screenshot 0p0s..6p0s 显示 UniXNU 菜单倒计时 10→2 s；约 10.46 s 后 `fairlady-uefi` 从 USB 消失，最终 adb/fastboot 空。
- 用户拍屏 `v15/v15_screen_photo.jpg`（3024x4032，1,218,576 B sha256 `e2293501…2e0b9`）转录见 `v15/v15_screen_photo_text.txt`（4,438 B sha256 `f66f6e33…bfd8`）与 `v15/v15_result.txt`（7,824 B sha256 `d8821135…69a7`）。屏幕因 BootProgress 环形回绕，上方块较晚、下方块较早（状态行 `ROOT setconf returned`）。较晚块：RAMDisk `present`、`root device selected 0x0000000010000000`（`md0`）→ `vfs_mountroot mounted; authentication pending` → `bsd_init: done` → `bsd_do_post - done` → `load_init_program enter` → `exec_load_machfile enter/returned` → `exec_process_signature enter/accepted`；较早块含 `IOFindBSDRoot`、`IOBSD resource wait 0x1e`、`root selection value=0`、detail 尾部 `…d0`。
- 结论：v15 已实机越过 v14 的 AMFI 空指针 panic 点，mockfs 根挂载与 launchd Mach-O 签名处理返回 accepted；但无内核阶段日志/用户态界面，不能确认 launchd/early userland 已运行或是否随后无日志挂起/异常。仍为 mockfs 早期诊断，不计正式验收；正式根需 `[kernel.prelink]` 预链接 APFS/HFS+ 与 Apple kext、OS/Data 卷/seed、trustcache 配置及 Mac 正式构建。


## 8. v16 可观测 EL0 fixture 与 trustcache sidecar 契约（2026-12-19）

- v15 fixture 是 `getpid`+`sysctl(HW_PAGESIZE)` 后 `b .` 的静默循环（`launchd.macho` 51,504 B sha256 `8e6cb803…79a0`，`launchd-static.macho` 32,968 B `707455cb…82e7`），无 console 输出也无 exit，无法观测用户态执行；其 `trustcache.bundle`/`trustcache.json`/`addresses.json` 对应 adhoc `LC_CODE_SIGNATURE` 的 cdhash，v15 ADT 未装 TrustCache 槽、未放 sidecar，仍到 accepted，说明 sidecar 不改变 accelerate/`ubc_cs_blob_add` 代码路径。
- v16 新增可观测 fixture `tools/fairlady-userland-probe.S` + `tools/build-fairlady-observable-fixture.py`（Actions 内生成并 verify）：入口 `write(1,"V16-USERLAND-OK\n",16)` → `open("/dev/console",O_WRONLY=1)` → 成功则 `write(fd,marker,16)` → `exit(22)` → `brk #0x16`（`_checkpoint: b .` 仅异常后），静态 ARM64 adhoc signed `launchd.macho` 51,536 B sha256 `6be11c2f…2d95`，cdhash `ea4bc913…6e4a`；`trustcache.bundle` 56 B sha256 `972d3687…cc95`、`trustcache.json` 566 B sha256 `2b219dc7…1e8ff9`、`addresses.json` 206 B sha256 `18a4bb0a…c97138`、`fixture.json` 580 B sha256 `a4946417…4b9508`。
- `tools/build-fairlady-payload.py` 新增 `--trust-cache`：校验 v2 bundle（1 module/1 entry、bundle hash），复制 sidecar 到 `EFI/UniXNU/Payloads/kernel.macho.trustcache`，给 ADT `/chosen/memory-map/TrustCache` 写入 16 零占位，并做互斥检查（有 sidecar 必有 ADT 槽，无 sidecar 不得有槽）；manifest 增记 `trust_cache` 与 `adt_memory_map.TrustCache`。v16 payload `v16/Mu-fairlady-payload-v16.img` 33,554,432 B sha256 `33164390…edfc`，manifest 2,236 B sha256 `fca96b2f…4a41`，ADT 11,360 B sha256 `dd466ea2…5267`（RAMDisk+TrustCache 各 16 零占位），`unixnu.toml` 336 B sha256 `7ca83630…0d0f`（`initrd=Payloads/launchd.macho`、`args` 含 `rd=md0`），`SHA256SUMS` 7/7 OK。
- v16 实机（v11 固件 boot → fairlady-uefi → stage → oem ramdisk）：主机 0 份 oem log/screenshot（oem ramdisk 返回后 USB 立即消失），用户拍屏 `v16/v16_screen_photo.webp` sha256 `b74e8d85…22c12`（转录 `v16_screen_photo_text.txt` sha256 `534c4c5a…6983`，结果 `v16_result.txt` sha256 `de2c5c02…e7b`）仍停最新可见行 `[XNU] exec_process_signature accepted`；未见 `V16-USERLAND-OK`、`initproc failed to start / exit status 22` panic 或寄存器转储。不能证明 EL0 用户态执行，不推断 launchd/early userland；stub/mockfs 契约本身已闭环，下一轮 v17 改用无依赖 EL0 探针（入口直接 exit/brk）+ 内核返回用户态前 BootProgress 标记并改进 host 捕获窗口；正式根仍需 `[kernel.prelink]` APFS/HFS+、OS/Data 卷/seed、trustcache 配置与 Mac 正式构建，v15/v16 均不计正式验收。


## 9. v17 裸 exit(22) EL0 探针实机结果与根文件系统边界（2026-12-19）

- v17 fixture 不再依赖 `write/open//dev/console/libc`：`launchd.macho` 51,440 B sha256 `90b0fb52…bdb64`，入口 `0x100000380` 直接 `mov x0,#22; mov x16,#1; svc #0x80; brk #0x17`，`LC_CODE_SIGNATURE` 合法（dataoff 32912 / 18528 B，cdhash `c26636e2…fa5a`），trustcache.bundle 56 B `3e9ffcb8…f3e7`。`mockfs` 根只提供最小 inode/文件；探针被 exec 并运行，不再经过 console 依赖路径。
- v17 Actions run 12（50455707044，commit `6e53f313…cd5aa2`）success；kernel.macho 21,553,512 B sha256 `9e2f68e3…cdd59`，仍为 source-only+mockfs（`_mockfs_vfsops`/`_mockfs_mountroot` 在，`_hfs_vfsops`/`_apfs_vfsops` 不在；AMFI NULL guard 在）。payload `v17/Mu-fairlady-payload-v17.img` 33,554,432 B sha256 `30ac5c68…c618`，ADT 11,360 B `ee532d9b…136f`（RAMDisk+TrustCache 零占位），payload-root `SHA256SUMS.txt` 7/7 OK。
- 实机 v11 固件 boot → fairlady-uefi(27.4 s) → stage(0.931 s) → oem ramdisk(0.035 s)；主机 0 份 oem log / 0 张 oem screenshot（oem ramdisk 后 USB 0.00 s 消失）；拍屏硬证据显示 XNU PANIC `initproc failed to start — no exit reason available — (signal 0, exit status 22 )`，`last stage: v17 proc_exit observed`，RECENT STAGES：`exec process signature accepted` → `v17 load_init_program returned` → `v17 ast_taken_user bsd_ast returned` ×2 → `v17 ast_taken_user return_to_user` ×2 → `v17 proc_exit observed`，caller `_proc_exit.cold.1+0x0`，`No fatal exception recorded before this panic`。详见 `v17/v17_result.txt`、`v17_screen_photo_text.txt`。
- 意义：这是 fairlady 首次由硬证据确认 mockfs 下的最小 EL0 用户态探针实际执行并发出裸 `exit(22)` syscall；比 v15/v16 的 mockfs/AMFI 诊断里程碑更进一层，但**仍不是正式 userland**：mockfs 没有 dyld/共享缓存/launchd/守护进程/UI。
- 正式根路线不变：需 `[kernel.prelink]`（含 `com.apple.filesystems.apfs`/HFS+ 等 Apple kext）、原始 kernelcache/OS/SystemOS/Data/APFS Data seed、trustcache、`root_match_volume_uuid` 等；本次不安装/不写 UFS，也不修改厂商 PE32。下一步在正式根/预链接配置具备后，再验证 launchd 存活与系统守护进程；不要把 v17 探针 exit(22) 计为正式验收。
