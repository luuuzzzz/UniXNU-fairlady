# v19 静态审计：payload、内核资格、显示交接与 iOS 26.6.2 完整根前置条件

日期：2026-12-19（UTC）；范围：**纯静态审计 + 主机侧安全重打包 + 只读脚本准备**。本轮设备未连接（Windows `adb devices -l` / `fastboot devices` 均为空），未执行 v19 实机内存诊断、未采集屏幕照片/oem log、未读取 live GPT；**不写内置存储/GPT/f2fs，不改厂商 PE32**；未实机前不推断苹果标、桌面、触控或挂根成功。

## 0. 结论摘要

1. **v19 内核资格为真，但不等于可挂根/进桌面**：`kernel.json` 中 `loadable=true`、`runtime_qualified=true`、`instruction_relocation_complete=true`，`device_runtime_tested=false`，`apple_prelinked_kexts=0`、`prelink_used=false`。这是真实 Mach-O 构建的结构资格，不是实机运行证明，也没有 21 GiB 系统根。
2. **原始 v19 payload 不能直接喂给冻结的 v11 固件**：上游 `unixnu build payload` 新契约假设 `UniXNU.efi`/`DarwinBoot.efi` 已在固件卷中，原始 v19 FAT 只有 `unixnu.toml`、`kernel.macho`、`kernel.macho.adt` 三个文件；而 v11 固件日志明确从 payload volume 加载 `\EFI\UniXNU\UniXNU.efi` 和 `Payloads/DarwinBoot.efi`。已保持原 v19 不改，另用本仓库经验证的 `tools/build-fairlady-payload.py` 以同一 `v19/kernel.macho` 重打包出 **`v19/Mu-fairlady-payload-v19-v11compat.img`**（补回两个 loader；ADT 仅 `random-seed` 与原始不同，语义一致），并切换 `v19/run-v19.ps1` 到该校验哈希。
3. **显示路径是 `GOP → boot_args.Video → vinfo/video_console → vc_fairlady_boot_logo`，不是完整 BootProgress/GopFramebuffer 驱动**：v19 内核有 `_vc_fairlady_boot_logo`、`_boot_progress_panic`，但**没有链接 `drivers/BootProgress/BootProgress.c`**，没有 `boot_progress_bind/putc/stage/active` 和 `GopFramebuffer` IOService 实现；`patches/xnu/zzz-boot-progress.patch` 未应用，镜像里只有 marker 字符串。是否能在真实面板上看到苹果标必须实机拍屏确认。
4. **完整 iOS 26.6.2（23G90）根仍缺大量前置条件**：23G90 IPSW 11 项资源已核验，但 OS/SystemOS 仍是 AEA 加密容器（需展开为约 21 GiB rootfs/cryptex/DSC）；当前既无设备上的 `darwin/darwin_var/darwin_nvram` 三卷与真实 `[userdata]` LBA/UUID，也无 Data seed、root UUID 匹配、Apple kext prelink/AMFI/IOKit 驱动集成；v19 预期只能到早期显示/启动日志后 mountroot 失败或 panic。
5. **安全只读工具已就绪**：`tools/analyze_v19_capture.py` 分析本地 v19 捕获（只读主机文件）；`tools/read_live_gpt_readonly.py` 只通过 adb 读命令采集 Flyme 12.7 live GPT/分区/容量/slot 并输出 JSON（不写设备、不调用 fastboot）。
6. **恢复包核验结论**：本地 Flyme 12.7 V2/V3 zip 是第三方移植 ROM（manifest `firmware_included=false`），不是完整恢复包；ColorOS OTA zip/ozip 是官方 OTA payload 形态，不是 EDL/firehose/完整 fastboot 回滚包；`F:\beifen\Image` 无校验清单；未找到 PLZ110 官方完整 EDL/fastboot 回滚包。备份未齐、二次确认未给前禁止任何内置存储写入/重分区/`set_active` 持久化。

## 1. v19 payload 静态审计

### 1.1 原始 v19（Actions run24 artifact，未改动）

文件：`v19/Mu-fairlady-payload-v19.img`，188,743,680 B（180 MiB），sha256 `c0c2ecaad7cf08a1ab769a568ecbb9aa76e1d7c1e3d68a3675dee6f0092117d9`；FAT16 boot sector 以 `eb 58 90 4d 54 4f 4f 34 30 35 30`（`MTOO4050`）开头，无 MBR 分区表（由 `mformat` 直接生成整卷 FAT）。

payload 内全部文件（3 个）：

| 路径 | 大小 (B) | SHA-256 |
|---|---:|---|
| `/EFI/UniXNU/unixnu.toml` | 251 | `e389b6d42545feddba43f8c6bb80cd60c344e7fe4b6c05bd483415cf18853ba2` |
| `/EFI/UniXNU/Payloads/kernel.macho` | 21,120,600 | `b7e86b2977a9879d9ed454a399f2e6314e9496ed4b286932ba97dcad9ebb0165` |
| `/EFI/UniXNU/Payloads/kernel.macho.adt` | 11,256 | `99eeb5f1ee8844f3abd9e2a1b515e8e5819347eb5429191bb9b7b9e1ee0376ae` |

**缺失**：`/EFI/UniXNU/UniXNU.efi`、`/EFI/UniXNU/Payloads/DarwinBoot.efi` 均不在原始 v19 FAT 中。上游 `scripts/unixnu/payload.py` 的说明写明 “The loader (DarwinBoot) is part of the firmware volume”，且 `loader='firmware'` 时不再写入 `[[driver]]`；这是新固件卷契约，而冻结 v11 固件不是该契约（v15 实机日志：`fairlady: \EFI\UniXNU\unixnu.toml on volume 2`、`fairlady: loading \EFI\UniXNU\UniXNU.efi (95232 bytes)`）。因此**原始 v19 payload + v11 固件在静态上就不完整**，不能直接作为有效内存诊断输入；`v19/payload.json` 只记录了上游打包字段，未断言 loader 存在。

原始 `unixnu.toml` 全文（无 `[[driver]]`、无 `initrd`/`rd=md0`）：

```toml
version = 1
[boot]
timeout = 10
default = "xnu"
[kits]
autoload = false
[[entry]]
id = "xnu"
title = "OnePlus 15T (fairlady) UniXNU"
type = "xnu"
path = "Payloads/kernel.macho"
args = "-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic"
```

原始 ADT memory-map / root 参数：

- 节点：`/device-tree/chosen/memory-map` 仅有 `name`，**无 RAMDisk、PackedRAMDisk、TrustCache 属性**（0 项）。
- 无 `root_match_volume_uuid` / root matching 属性；无 `Data` seed（无 `scratch-data.img`）；无 trust cache。
- `/device-tree/chosen` 关键值：`dram-base = 0x0000000080000000`（2 GiB）、`dram-size = 0x80000000`（2 GiB）、`darwinboot-memory-size = 0x130000000`（5,100,000,000 B；来自 board `owned_memory_size` 占位值）、`boot-args` 与 toml 相同、`amfi-allows-trust-cache-load = 1`、`amfi-only-platform-code = 1`、`kernel-ctrr-to-be-enabled = 0`、`crypto-hash-method = "sha2-384"`、`nvram-bank-count = 1`、`nvram-bank-size = 0x200000`（2 MiB）、`nvram-proxy-data = 8192 B`、`random-seed = 64 B`。
- `/device-tree/defaults/vmm-present = 1`；`/device-tree/compatible = "oneplus,fairlady\0qcom,sm8850"`；`model = "OnePlus 15T"`；`timebase-frequency = 19200000`；GICv3 `reg = 0x17000000`；CPU0 单核；`amfi-*` 等按 board 生成。
- `dram_size=0x80000000` 与 `owned_memory_size=0x130000000` 仍是 sheng 占位值，需真机 `/memory/reg` 核对；**本轮未改**。

### 1.2 v11 兼容重打包（新产物，保留原 v19）

`v19/Mu-fairlady-payload-v19-v11compat.img`：188,743,680 B（180 MiB），sha256 `d4ba051ee7dfc7f030ad5b9453c760715a61f42275d55f3ccf06d34de989ceef`；manifest `v19/v19-v11compat-manifest.json` sha256 `768cb31e9626e3894e6c9b0b39d415e0e37fedaf6ea36abafc28f07b7618580f`；由 `tools/build-fairlady-payload.py` 用 `payload-root` 的 `UniXNU.efi`/`DarwinBoot.efi` 副本在 `/tmp/pr19` 重打包，仓库 `payload-root` 未被改动。内容 5 个文件（MBR 分区表 + 1 MiB 偏移的 FAT16，和 v17 实机验证过的格式一致）：

| 路径（固件不区分大小写） | 大小 (B) | SHA-256 |
|---|---:|---|
| `/EFI/UniXNU/UniXNU.efi` | 95,232 | `07b71eade003430f51cfbab7635d7927c825252e5505cb6bff1f2c951f5f1e28` |
| `/EFI/UniXNU/unixnu.toml` | 295 | `f77e4ead442e2bda8864078faa7e6bedcfc69516be2dd335fd794ac5d4dbe3ce` |
| `/EFI/UniXNU/Payloads/DarwinBoot.efi` | 25,600 | `86ae287e360abfe6e4a7768da5e6be804556ef7ce04fd746631ee674293b30a9` |
| `/EFI/UniXNU/Payloads/kernel.macho` | 21,120,600 | `b7e86b2977a9879d9ed454a399f2e6314e9496ed4b286932ba97dcad9ebb0165`（与 v19 完全相同） |
| `/EFI/UniXNU/Payloads/kernel.macho.adt` | 11,256 | `7af3d7c49eff1b78e0c876927e71edf655465590b8d52b4244b2aed3ee572269` |

语义核对：重打包 ADT 与原始 v19 ADT 的节点/属性集合完全一致，唯一字节差异为 `/device-tree/chosen/random-seed`（64 B，每次生成随机）；`memory-map` 仍是空的（仅 `name`），dram/owned/boot-args/AMFI 值相同。重打包 `unixnu.toml` 增加 `[[driver]] path = "Payloads/DarwinBoot.efi"`、`timeout = 10`、`title = "OnePlus 15T (fairlady) UniXNU"`，仍无 `initrd`/`-rd=md0`；kernel args 不变。`v19/run-v19.ps1` 已改为校验并使用 v11compat 镜像（仅 `fastboot boot/stage/oem ramdisk`、`oem log/screenshot/get_staged`，无 flash/erase）。

### 1.3 v19 内核资格与资源验证

- `v19/kernel.macho`：21,120,600 B，sha256 `b7e86b2977a9879d9ed454a399f2e6314e9496ed4b286932ba97dcad9ebb0165`；Mach-O `cputype=0x100000c` arm64e、`filetype=2` MH_EXECUTE、`ncmds=25`、UUID `c71f02b329653ecc93988915830464c4`，`__TEXT.vmaddr=0xfffffff007004000`；符号 94,786、未定义符号 0、`nextrel=0`、`nlocrel=113,594`；含 `Darwin Kernel Version 25.6.0`、`xnu-12377.121.6`、显示/touch marker 与 NativeUfs markers。
- `v19/kernel.json`：`loadable=true`、`runtime_qualified=true`、`instruction_relocation_complete=true`、`device_runtime_tested=false`（`tools/qualify-fairlady-xnu12377.py` 由真实 Mach-O 计算，未手改标志）；`target.source_only=true`、`target.apple_prelinked_kexts=0`、`provenance.prelink_used=false`。
- 源 pin：Apple xnu-12377.121.6 commit `ac9718fb...f252216f`；annibale-kernel `8ef044f2...c89554e`；annibale-userland `9d1d5bcc...f0b05e103`；IOStorageFamily `e45fbe30...b00e0bff`。
- Actions run `50478888204`（run24，head `e5e3d46`）成功，日志归档 `gh-run-24/actions-run.log`；既有 fail-closed 门禁、11 项资源核验均保留并 PASS。

## 2. 显示交接静态审计（GOP framebuffer → XNU）

### 2.1 已存在路径

1. UEFI/DarwinBoot：`drivers/DarwinBoot/DarwinBootPkg/Driver/BootVideo.h` 的 `DarwinBootVideoFromGop` 负责把 UEFI GOP 转成 XNU `boot_args.Video`：要求 `PixelBlueGreenRedReserved8BitPerColor`，`RowBytes = PixelsPerScanLine * 4`，检查 FrameBufferBase/FrameBufferSize/Bytes，并写 `Video[6] = {FrameBufferBase, 1, RowBytes, HorizontalResolution, VerticalResolution, 32}`。
2. XNU：`arm_init.c` 顺序为 `PE_init_platform(FALSE,args)` → … → `PE_create_console()` → `PE_init_platform(TRUE,...)`；`pe_init.c` 的 `PE_init_iokit()` 在 `pe_prepare_images()` 后由 fairlady overlay 调用 `vc_fairlady_boot_logo(18)`。
3. `video_console.c`：`initialize_screen`/`vc_initialize` 建 `vinfo`；`vc_blit_rect_32` 在 `sourceRow == 0` 时把 `dataPtr` 当像素值（`data = (unsigned int)(uintptr_t)dataPtr`），所以 `vc_fairlady_boot_logo` 使用的 `0x333333`/`0xFFFFFF` 是**有意的伪指针像素值**，不是空指针解引用；logo 使用 `kDataIndexed` + `fairlady_logo_clut`。

### 2.2 v19 实际符号（Mach-O symtab，`__TEXT` base `0xfffffff007004000`）

| 符号 | VM 地址 | RVA (`addr - __TEXT.vmaddr`) |
|---|---|---:|
| `_vc_fairlady_boot_logo` | `0xfffffff0075234d0` | `0x51f4d0` |
| `_vc_blit_rect` | `0xfffffff007522e24` | `0x51ee24` |
| `_vc_progress_initialize` | `0xfffffff00752378c` | `0x51f78c` |
| `_vc_progress_set` | `0xfffffff007523a7c` | `0x51fa7c` |
| `_vc_progress_task` | `0xfffffff007523840` | `0x51f840` |
| `_initialize_screen` | `0xfffffff007523da0` | `0x51fda0` |
| `_PE_initialize_console` | `0xfffffff007bfdfa0` | `0xbf9fa0` |
| `_PE_init_iokit` | `0xfffffff007bfe0e0` | `0xbfa0e0` |
| `_PE_init_platform` | `0xfffffff007bfe52c` | `0xbfa52c` |
| `_PE_create_console` | `0xfffffff007bfe958` | `0xbfa958` |
| `_boot_progress_panic` | `0xfffffff007aa0598` | `0xa9c598` |

### 2.3 明确缺口（不要误报已接通 BootProgress/GopFramebuffer）

- v19 符号表**不存在** `_boot_progress_bind`、`_boot_progress_putc`、`_boot_progress_stage`、`_boot_progress_active`，也不存在真实 `GopFramebuffer` IOService 实现；镜像里 `GopFramebuffer`/`BootProgress` 仅为 marker 字符串。
- 上游 `drivers/BootProgress/BootProgress.c` 未编入 XNU；上游 `patches/xnu/zzz-boot-progress.patch`（涉及 `arm_init`/`startup`/`video_console`/`serial`/`pe_kprintf`/`bsd_init`/`kern_exec` hooks）未应用到 xnu12377 构建。
- 当前可成立的描述仅是：“UEFI GOP 经 `boot_args.Video` 交给 XNU，内核 `video_console` 用 `vc_fairlady_boot_logo` 绘制 logo/进度条，早期 panic 通过 `_boot_progress_panic`/video console 打屏”；**AA616_P_7_A0020 面板驱动、backlight/DCP、GopFramebuffer 绑定、是否 scanout 到 OLED 均未实机确认**。
- 后续（设备连接且不写 UFS）：运行 `v19/run-v19.ps1` 一次；`oem log`/`oem screenshot` 可能仍是 UEFI GOP 缓冲快照，**必须同步拍实体屏照片**；用 `tools/analyze_v19_capture.py --dir <capture_dir>` 归档最后一行、panic/寄存器命中与图片统计。若停在 UniXNU 菜单/找不到入口/无苹果标，再检查 `fairlady` loader、ADT 传入的参数与 `boot_args.Video` 字段，不能反复盲试。

## 3. iOS 26.6.2（23G90）完整根与桌面静态审计

### 3.1 已核验的 23G90 资源（11/11，见 `resources/fairlady-userland-resources.json`）

| 组件 | IPSW 路径 | 大小 (B) | SHA-256 前 16 位 | 校验语义 |
|---|---|---:|---|---|
| KernelCache | `kernelcache.release.v57` | 22,036,069（解压 `kernelcache.decompressed` 72,712,192，sha256 `a17cd978…a7d6165`） | `ca27ef86…` | BuildManifest SHA-384 匹配 |
| OS | `094-96558-090.dmg.aea` | 8,388,608,000 | `6f0a09d9…` | AEA zip CRC；SHA-384 为容器/成员摘要，不能替代展开后 root hash |
| Cryptex1,SystemOS | `094-95851-092.dmg.aea` | 2,013,265,920 | `4b46576e…` | 同上 |
| StaticTrustCache | `Firmware/094-96558-090.dmg.aea.trustcache` | 85,897 | `62fc3c…` | SHA-384 匹配；v2 内层 3,577 entries |
| Cryptex1,SystemTrustCache | `Firmware/094-95851-092.dmg.aea.trustcache` | 2,807 | `30310e18…` | SHA-384 匹配；v2 内层 115 entries |
| Cryptex1,AppOS | `094-96441-094.dmg` | 14,680,064 | `a2feda11…` | SHA-384 匹配 |
| Cryptex1,AppTrustCache | `Firmware/094-96441-094.dmg.trustcache` | 431 | `8473b31e…` | SHA-384 匹配；v2 内层 16 entries |
| Cryptex1,AppVolume | `Firmware/094-96441-094.dmg.root_hash` | 229 | `c651c802…` | SHA-384 匹配 |
| SystemVolume | `Firmware/094-96558-090.dmg.aea.root_hash` | 229 | `6110e736…` | SHA-384 匹配 |
| Cryptex1,SystemVolume | `Firmware/094-95851-092.dmg.aea.root_hash` | 229 | `67077b46…` | SHA-384 匹配 |
| DeviceTree | `Firmware/all_flash/DeviceTree.v57ap.im4p` | 67,878 | `912c9f38…` | SHA-384 匹配 |

- 23G90 `kernelcache.decompressed` 为 arm64e `MH_FILESET`（filetype 12），`ncmds=311`，含 **298 个 `LC_FILESET_ENTRY`：`com.apple.kernel` + 297 个 Apple kext**。列表中包含 APFS/HFS+/LIFS、AMFI、CoreTrust、AppleImage4、Sandbox、AppleMatch、AppleBSDKextStarter、IOStorageFamily、IONVMeFamily、EffaceableStorage、NANDConfigAccess、IOMobileGraphicsFamily/DCP/H18P、ApplePMGR/T8150PMGR、AppleARMPlatform、AppleT8110DART/IODARTFamily、AOP2/AOPTouchKext、Multitouch/SPI/GPIOIC/SMC/SEP/AGXG18P 等名称；这些是 iPhone18,3/v57ap 的 kext 身份/清单，**不能直接当作 fairlady 的可用 prelink**。
- 三份 `.root_hash` 各 229 B，分别为 IM4P `isys`/`cssy`/`casy` 类 root hash；`resources/fairlady-trust-bundle.json` 仍是旧 21H461 bundle（61,356 B，build 21H461，2 modules 2478+76 entries），**不是当前 23G90，v19 未使用**。
- 11 项资源里 SHA-384 用于对照 IPSW `BuildManifest`/IM4P 摘要（区分 `raw_sha384` 与本地 SHA-256 pin）；v19 payload/ADT 的 root hash/trust cache/Data seed 均未打包。

### 3.2 完整根布局与为何 180 MiB 装不下

- 参考 23G90 根展开总量约 **21 GiB**：rootfs 14 GiB + cryptex 5.9 GiB + App cryptex 15 MiB + DSC 5.9 GiB；OS/SystemOS 是 AEA 加密 `.dmg.aea`（解包展开约 9.76 GiB + 5.26 GiB），不是可直接放进 FAT payload 的裸目录。
- 参考 `root26.apfs` overlay 仅 6.4 MB，只含 `/fw/gen80000_zap.mbn` 与 `/lib/libannibaleair.dylib`；**它不是系统根**。真正根需要以下 UFS 三卷（参考 `sda35/36/37`）：`darwin` 16 GiB、`darwin_var` 103.969 GiB、`darwin_nvram` 32 MiB，需要 F2FS 缩容 + GPT 重写，当前未批准、未执行。
- 即使将 payload 扩到 180–192 MiB 也只能容纳约一个内核 + 小诊断数据，不能容纳完整根；RAM 根卷只可作为“精简诊断”，不能作为正式 iOS 26 桌面方案。

### 3.3 `apple_prelinked_kexts=0` / `prelink_used=false` 下进桌面还缺什么

1. **完整 rootfs/cryptex/DSC 展开与布局**：OS/SystemOS/AppOS/AppVolume/SystemVolume 及三份 root hash/trust cache 与 DSC（当前仅有 IPSW 容器与校验，未做成可挂载卷）；需要真实 Data seed（`scratch-data.img`）或真实 `darwin_var` 卷。
2. **真实 UFS/APFS 卷与 UUID 匹配**：fairlady 真实 GPT 的 `darwin/darwin_var/darwin_nvram` 分卷、`root_match_volume_uuid`（当前 ADT 无 memory-map/root matching）、Data seed UUID 匹配；未批准前不能写 UFS。
3. **Apple kext 集成/预链接**：参考直接复用 `source_only=true` + 0 Apple prelinked kexts，但 23G90 的 APFS/HFS+/AMFI/IOKit/AppleBSDKextStarter/MobileFileIntegrity 等 kext 身份与 fairlady 的 v57ap 硬件匹配、加载顺序、prelink 或运行时 kext 装载机制尚未在本 fork 上线；当前内核只有开源的 NativeUfs/AMFI 占位/文件系统基础路径，不能声称能挂载 APFS 根。
4. **fairlady UFS 驱动与板级补丁**：NativeUfs 3 个补丁（power-on、SMMU window `0xd0000→0x100000`、HIBERN8 exit）保留在 `xnu12377/files/bsd/dev/fairlady/NativeUfs.cpp` + SMMU 测试通道；但真实设备 UFS 根尚未启用，`[userdata]` 仍是 sheng 占位 LBA。
5. **fairlady 专属固件/库**：GPU zap `gen80000_zap.mbn` 未从 fairlady 提取/校验；arm64e `libannibaleair.dylib` 未在 macOS/Xcode 构建（参考大小 14,456,000 B，仅参考设备 hash）。
6. **显示/触控/用户态守护**：AA616_P_7_A0020 面板驱动/RawFiles、GopFramebuffer/BootProgress 绑定、synaptics-s3910 驱动（含 owner-data/keys 栈）未完成；即使挂根也没有 launchd/SpringBoard/UI 就绪证据。
7. **备份/批准**：完整 GPT/关键分区/userdata 备份与回滚包未就绪；未获二次确认前禁止任何分区写入、格式化和 `set_active` 持久化。

## 4. 内存、NativeUfs、触控与恢复包要点

- **内存**：`dram_size=0x80000000`、`owned_memory_size=0x130000000` 仍为 sheng 占位；真机 `/proc/meminfo` `MemTotal=15,436,976 kB` 仅旁证不可作 `/memory/reg` 来源；待设备回 Flyme 12.7 + adb 后只读读取 `/memory/reg` 再决定，禁止盲改。
- **NativeUfs 三补丁**：保留并验证存在；SMMU 测试通过记录保留；本轮未写 UFS。
- **触控**：`resources/fairlady-display-touch-config.json` 参数保留；参考 `FairladyTouch.cpp`/`TouchPlatform.h`/`S3910.c`/`GeniSpi.c` 已读取静态核对，但依赖的 `SpmiV8.h`、`OriginalHidDeviceABI.h` 等上游文件缺失，硬件 MMIO/RPMH/SPMI/GPIO 值来自 infiniti 参考，不能直接认定 fairlady 可用；详见 `docs/2026-12-19-touch-port-plan.zh.md`。
- **恢复包/备份**：见 `docs/2026-12-19-ufs-dual-boot-plan.zh.md` 的新增核验段落；PLZ110 官方完整回滚包未就绪，禁止任何写入。

## 5. 设备连接后的只读执行顺序（本轮未执行）

1. 连接手机到 Flyme 12.7 且 `adb devices -l` 可见：先运行只读采集 `python tools/read_live_gpt_readonly.py --adb C:\Android\adb.exe --out v19/live-gpt-readonly.json`，核对 `userdata` GPT entry、容量、剩余空间、slot；成功且人工复核后才允许更新 `board.toml [userdata]` 的真实 LBA/UUID，禁止再使用 sheng 占位。
2. 备份与二次确认完成前不写 UFS；若要跑内存诊断，使用 `v19/run-v19.ps1`（已指向 v11compat）一次，按提示拍实体屏照片与复制 `v19_oem_log_*.txt`/`v19_screen_*.bmp`，随后运行 `python tools/analyze_v19_capture.py --dir v19` 并归档；预期无完整根，停在 mountroot/早期 panic 属预期，不反复试。
3. 任何实机结果、照片和日志未归档前，`device_runtime_tested=false`，不推断苹果标/桌面/触控/挂根成功。
## 6. 证据边界与未执行项

- 本轮未连接设备：Windows `adb devices -l` 与 `fastboot devices` 均为空；未运行 `v19/run-v19.ps1`，无 v19 实机屏幕照片、`oem log`、`fastboot_v19.log` 或寄存器证据，不能声称苹果标/BootProgress/触控/挂根已工作。
- 未执行 `tools/read_live_gpt_readonly.py`；`board.toml [userdata]` 保持 sheng 占位值，未改。
- 未执行任何 fastboot flash/erase、adb 写命令、UFS/GPT/f2fs 写入，未改厂商 PE32；`payload-root` 未被修改（重打包在 `/tmp/pr19` 完成）。
- 未修改 `xnu.yml` 源码/构建门禁/内核；仅新增静态审计文档、只读脚本、v11compat 载荷与 `run-v19.ps1` 指向/哈希更新、board/defconfig 过时注释及 porting.toml 记录。任何后续实机或 UFS 操作需用户另行确认，且 UFS 写入前必须完成备份与二次确认。


## 7. 2026-12-19 20:06 首次 v19 实机内存诊断（照片证据）

- 设备 `3B164G01TZH00000` 在 bootloader 下执行一次 `v19/run-v19.ps1`（v11 固件 `Mu-fairlady.img` → `fairlady-uefi` → stage v11compat payload → `oem ramdisk`）。主机端：boot/stage/oem ramdisk 均 exit=0；`fairlady-uefi` 之后间歇出现并消失；1.79s 时 `oem log`/`oem screenshot` 1200ms 超时，没有生成 oem log/BMP；最终 adb/fastboot/PnP 均空。无 flash/erase/format/写 UFS 或 GPT。
- 用户实拍照片：`v19/v19_photo_real_device_20261219.webp`（1,791,614 B，3024×4032 WebP，sha256 `87f00f3d7e5568113334e3292c6c34db79bc341f1990197e761ecc7cf872b252`）。照片屏幕为 UniXNU 0.1.0 菜单残帧 + DarwinBoot 日志：`DARWINBOOT: video base=0xFC300000 display=1 row=4864 width=1216 height=2640 depth=32`、`DARWINBOOT: inputs validated; exiting boot services`、`DARWINBOOT: hand-off to the kernel`、`kernel va 0xFFFFFFF007004000 pa 0x0C0004000 ... row 4864 bytes 32 bpp`、`entry words 140000ED D503201F D503201F D503201F`、`CurrentEL 1` 寄存器转储、`ID_AA64MMFR0_EL1 ...` 及顶部绿条；同时有 UEFI 侧 `tz_armv8_smc_call failed, TZStatus=0xFFFFFFFF SmcId=0x2002201` 重复行、`DBI dump table info not found, Status=(0x0)`、`App Log Flush : 0 ms`。
- 分流：实机只到 **DarwinBoot 校验与 handoff 执行**，GOP 参数已被 DarwinBoot 接受为 `base=0xFC300000 / 1216×2640 / row=4864 / 32bpp`；没有观察到 XNU 执行后的苹果标、进度条、BootProgress 文本或 XNU panic。依据 `docs/zh/porting/soc-porting.md`：绿条/`inputs validated; exiting boot services` 只证明入口交接代码执行，不证明 XNU 运行；旧 UEFI 画面残留不能当作 XNU 显示证据。`v19/kernel.json` 的 `device_runtime_tested` 保持 `false`；不推断苹果标/挂根成功。
- 归档：`v19/v19-real-device-record-20261219.txt`；主机日志在 Windows 项目目录 `v19/fastboot_v19.log`（sha256 `57fa8c48aa56333524e511c5aa9ec20b56d3a9cf0ddc7ee51d9658c6ff1bbe23`）、`v19/v19-capture-analysis.json`。设备未回 Flyme adb，`tools/read_live_gpt_readonly.py` 未执行，`board.toml [userdata]` 未改。
