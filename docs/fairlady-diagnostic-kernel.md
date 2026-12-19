# fairlady 同平台公开 `kernel.macho` 调查与过渡诊断评估

> 结论：在 sheng / infiniti / pma120 / piano / lafa 等 SM8850 或同平台公开仓库中，唯一可匿名下载的已构建 UniXNU `kernel.macho` 是 **`ky554640/UniXNU-lafa` 的 rolling release `ci-build`** 里的 `kernel.macho`。它**只能标为“过渡诊断内核，非 fairlady 正式构建”**，仅用于无 Mac / 无 GitHub 账号时提前联调 boot → stage → oem ramdisk 的首次 XNU 观察；**未实机前不推断 XNU 能启动**，也不能替代 fairlady 的正式构建（`docs/fairlady-xnu-macos-build.md` 的 Mac 脚本）。

## 1. 找到的公开内核（唯一可下载项）

| 字段 | 值 |
| --- | --- |
| 仓库 | `https://github.com/ky554640/UniXNU-lafa`（realme GT8 Pro / lafa，SM8850） |
| 发布页 | `https://github.com/ky554640/UniXNU-lafa/releases/tag/ci-build`（rolling） |
| 资产 URL | `https://github.com/ky554640/UniXNU-lafa/releases/download/ci-build/kernel.macho` |
| 大小 | **21,535,120 B**（页面显示 ~20.5 MB） |
| SHA-256 | **`8676d59b8bf1c3ab98e672dc5891c372506c167457bf5a0d7334d21dc3bda598`** |
| 构建 commit | **`f7ec5c6d2885fc552f29073e5d4d202c9f9cb925`**（lafa main HEAD，2026-11-10 21:46:13 +0800，“CI: mirror payload.img.gz to an artifacts branch for SSH fetch”；内嵌版本串编译时间 `Tue Nov 10 13:53:15 UTC 2026` 与该提交后 7 分钟的 CI 触发吻合）。`ci-build` tag 自身指向 `aa413f1548ea57bd368c492517eb666b67fbe00e`（2026-11-01），但资产在 2026-11-10T13:56Z 被新构建 cover 覆盖。 |
| 构建日志 | 同 release 的 `actions-build.log`（5,187 B，sha256 `1fb2d6145292b28e50099a0d49d381883090aed5907e54cb2dea8ec62e4eaf96`）：`upstream-d9460ebbbf43-a37d6b2af5d5`，bootstrap 首轮因 `_corecrypto_kext_start` 未定义失败 → prepare storage headers + 4 个 archive builder（corecrypto-14 ×2、libpthread-kernel、arm-platform）→ 重编成功 → 输出 `out/lafa/kernel/kernel.macho (source only; no prelinked Apple drivers or root filesystem)` → payload/ADT。 |
| 同 release 其他资产 | `payload.img.gz` 6,842,879 B sha256 `22bc35fa84f675979a38d722a5922eb8d56ebb8ccf12589ecea60448e54128ff`；`payload.img` 188,743,680 B sha256 `5c945e844d23dc55103acb4a4b90f443fef15aaa1d3cf005121f6bea3b3905c5`（其中 `EFI/UniXNU/Payloads/kernel.macho` 与 release asset sha256 完全一致）。 |
| 二进制核对（VM） | Mach-O 64-bit arm64 `MH_EXECUTE`：magic `0xfeedfacf`、cputype `0x100000c`、filetype 2、flags `0x200001` (NOUNDEFS\|PIE)、ncmds 25、LC_UUID `754c0c4a-67ab-376a-a3ea-a9455f255a73`；LC_BUILD_VERSION platform 2 (iOS)、minos 0x110000 (17.0)、sdk 0x110000；`__TEXT` vmaddr `0xfffffff007004000`（与 fairlady ARM64_LINK_ADDR 相同）；`__PRELINK_*` vmsize 0（source-only 无预链接）；内嵌版本串 `Darwin Kernel Version 23.6.0: Tue Nov 10 13:53:15 UTC 2026; runner:ios-obj/DEVELOPMENT_ARM64_BCM2837`；字符串包含 `lafa`/`UniXNU`，`fairlady` 出现 0 次。 |
| lafa payload 的配置/ADT | unixnu.toml：`title="realme GT8 Pro (lafa) UniXNU"`, `args="-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 native-ufs-probe=10"`；embedded ADT 11,176 B（旧版，无 fairlady 的 vmm-present / kernel-ctrr-to-be-enabled）。**不用 lafa 的 payload/ADT/unixnu.toml**，只取它的 `kernel.macho`。 |

## 2. 与 fairlady 的构建条件对比（为什么可当过渡诊断、为何不是正式构建）

| 项 | fairlady | lafa（release 内核） | 判断 |
| --- | --- | --- | --- |
| SoC / 平台 | SM8850 (Kaanapali) | SM8850 (Kaanapali) | 同平台 |
| UniXNU upstream rev | `d9460ebbbf43dd7f21b0ef3f62e9437c35b2315c` | 日志 `upstream-d9460ebbbf43-a37d6b2af5d5`（同 rev） | 同 |
| `patches/unixnu-source-kernel.patch` sha256 | `21d7dcca5a0e8a97c29b995ade38c85ae84e6d462f93ebcbf7ddc37ead2f96e9`（209,514 B，v15 AMFI guard + LATE_PATCH） | 同一 sha | 同 |
| defconfig | `configs/fairlady_defconfig` 14 条 `CONFIG_XNU_*` | `lafa_defconfig` 与 fairlady 仅首行注释不同 | 同 |
| `[kernel] archives` | 4 项（corecrypto-14 ×2、libpthread-kernel、arm-platform） | 同 4 项 | 同 |
| `source_only` | 本轮已在 `board.toml` 补 `true` | `true` | 同 |
| 板级补丁（关键差异） | 当前仓库**没有** SM8850 NativeUfs 的 3 个板级补丁 | lafa xnu.yml 在 build 前对 `drivers/NativeUfs/NativeUfs.cpp` 应用 `wsl_install/patch-native-ufs-poweron.py`、`patch-native-ufs-smmu-window.py`、`patch-native-ufs-hibern8-exit.py`（UFS 控制器上电、SMMU 窗口 0xd0000→1 MiB、退出 UniPro HIBERN8） | **不等价点**：lafa 内核含这 3 个 SM8850 UFS 修复，fairlady 将来按本仓脚本自编的内核不含；首次联调不排除 UFS 驱动行为差异带来 panic/挂起，但也可能正好帮忙避开 UFS 早期问题。 |
| ADT | fairlady `make-fairlady-adt.py` 从 board.toml 生成（含 `/defaults vmm-present=1`、`/chosen kernel-ctrr-to-be-enabled=0`、dram 0x80000000、owned 0x130000000） | lafa 的 ADT 仅 11,176 B、无这两个属性、dram 0x20000000 | 仅取 lafa 内核文件；ADT 用 **fairlady 自己的** 生成物 |
| DTB | fairlady 合并 DTB（v11 已实机被 UniXNU/DarwinBoot 读取） | lafa DTB | 用 fairlady 自己的 DTB |
| 启动参数 | `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 -no_slto_panic` | 含 `native-ufs-probe=10`（lafa 自己的 root 探测参数） | 用 fairlady 自己的 args；不照搬 lafa 的 `native-ufs-probe=10` |
| 内核来源标记 | 正式构建：本仓 Mac 脚本产物 | 仅 **“过渡诊断内核，非 fairlady 正式构建”** | 任何正式结论/验收不得引用 lafa 内核 |

## 3. 其他候选仓库调查结果（均无公开可下载二进制）

| 仓库 / 项目 | 平台 | 状态 / 是否有公开 kernel.macho |
| --- | --- | --- |
| `UniXNU/UniXNU-sheng` | SM8550 | 无 release；官方参考，无公开 kernel 二进制 |
| `Sunshineix/UniXNU-pma120` | SM8850 (OPPO Find X9 Ultra) | README 称 skeleton 未 build 未 boot；无 release |
| `daisukiKaffuChino/UniXNU-pudding` | SM8850 (Xiaomi 17) | 已跑通 iPadOS 17.7.11，但 UEFI fork 与 sm8850-common 未发布；无 release |
| `mzakamin-hub/UniXNU-iceland` | SM8850 (OnePlus Pad 4) | 已是 macOS 27.3 / HakiOS xnu-12377 体系，非 UniXNU kernel.macho；无 release |
| `K1ym/UniXNU-wuji` | SM8850 (Legion Y700) | 仓库只有 `records/*.sha256` 与日志，无二进制、无 release |
| `aogg2023/songyuan-device` | SM8850 (Redmi K90 Pro Max / myron) | 未见二进制或 release |
| `peiyuesheng666/UniXNU-PHY120` | SM8650 | 无 kernel.macho |
| `code002-2/UniXNU-piano` | SM8750 | 仓库网页被合规拦截无法读取；UniXNU 文档记其 CI prelink 产物 51,806,208 B，但未发现公开下载链接 |
| `waliur29/infiniti-darwin` | SM8850 (OnePlus 15) | HackiOS ramboot 实验，非 UniXNU；仓库只有脚本/文档/状态，无 UniXNU kernel.macho |
| `waliur29/UniXNU-infiniti` | SM8850 (OnePlus 15，`Osilvfe/UniXNU-fairlady` 的 fork) | README 称已到 Hello 设置界面；docs 引用 `artifacts/current/run227/...boot.img`（预链接 128,131,072 B），但 Releases 为空、仓库树中无二进制（`artifacts/` 不在 git 中） |
| `ky554640/UniXNU-lafa` | SM8850 (realme GT8 Pro) | **有公开 rolling release `ci-build`，含可下载 kernel.macho（上表）** |

（GitHub REST API 匿名被限流，以上用 GitHub 网页 + blobless clone + raw 文件 + `git ls-remote` 核对；`Osilvfe/UniXNU-fairlady` 自身 Releases 为空、仅 1 个 fork。）

## 4. 用 fairlady ADT/DTB 配 lafa 内核跑 boot → stage → oem ramdisk 的可行性与风险

**可行性：具备基本条件，可做一次受控的过渡诊断测试。**
- v11 已实机验证：UniXNU 0.1.0 从 volume 2 [oem] 读到 `unixnu.toml` 与 `UniXNU.efi`，DarwinBoot.efi 加载并 installed EL1，无 Synchronous external abort；仅因 payload 缺 `Payloads/kernel.macho` 返回 `Not Found; firmware retained`。把 lafa `kernel.macho` 放进 `payload-root/EFI/UniXNU/Payloads/kernel.macho` 即可越过这个 Not Found 缺口。
- lafa 内核与 fairlady 的 UniXNU 源码/补丁基线逐项同源（同 SM8850、同 upstream d9460eb、同 patch sha、同 defconfig/archives、同为 source-only，且 `__TEXT` link addr `0xfffffff007004000` 相同），由 `tools/build-fairlady-payload.py` 用 fairlady 的 `board.toml` 重新生成 ADT（含 vmm-present=1 / kernel-ctrr-to-be-enabled=0）、检查 `unixnu.toml` 无 `rd=md0`、更新 SHA256SUMS 并打 diag payload 即可沿用 v11 的 boot → stage → oem ramdisk 流程。
- 本轮的明确标注：镜像/文件/manifest 名带 `diag`，来源写明 `lafa ci-build f7ec5c6 (非 fairlady 正式构建)`；禁止把结果算作 fairlady 正式内核验收。

**风险（必须在实机前知晓）：**
1. **NativeUfs 补丁差异**：lafa 内核是在 lafa CI 打了 3 个 SM8850 UFS 补丁（power-on / SMMU window / HIBERN8 exit）之后编出的，fairlady 当前源码树没有这三个补丁；若 XNU 早期初始化走到 NativeUfs，行为可能与本仓自编内核不同（可能更易通过 UFS 阶段，也可能因板级假设差异 panic）。
2. **板级配置差异**：lafa 的 board.toml/ADT/DTB/cmdline 与 15T 不同（例如 lafa 的 `native-ufs-probe=10`、dram 0x20000000）。本方案只复用它的 `kernel.macho`，ADT/DTB/args 全部用 fairlady 自己的；但 lafa 内核里写死的板级默认值/字符串仍是 lafa。
3. **source-only 边界**：没有预链接 Apple 驱动与 rootfs，即使进入 XNU 也只能到早期启动阶段，后续 root mount/用户态不可达属预期。
4. **不是 fairlady 正式产物**：无法排除 lafa 提交与资产构建环境的未知差异；结果只用于观察第一阶段分流（X0–X7：pmap / ADT / DTB / IOKit / 显示黑屏）。
5. **未实机前不推断**：目前只完成静态核对与哈希/头校验，未写入任何 payload，未实机运行；不得声称“XNU 能启动”。

**若用户确认采用过渡诊断内核，执行方式（仅命令示例，本轮不预先打包）：**

```bash
# Windows/Linux 均可（纯 Python FAT16 打包器，不需要 mtools）
python3 tools/build-fairlady-payload.py \
  --kernel diagnostic-kernels/lafa-ci-build/kernel.macho \
  --output Mu-fairlady-payload-v12-diag.img \
  --manifest v12-diag-manifest.json
```

随后严格沿用 v11 的 `fastboot boot Mu-fairlady.img` → `stage Mu-fairlady-payload-v12-diag.img` → `oem ramdisk` 流程，并填写 `porting.toml` 里的 v12 实机记录模板（DARWINBOOT 加载结果、是否进入 XNU、最后一行内核输出、是否 panic、oem log/屏幕照片文件）。

## 5. v13 根挂载循环的 FS 驱动结论（2026-12-19）

- v13 已实机证明 `rd=md0` + ADT 16 字节全零 `RAMDisk` 占位 + DarwinBoot 写入 + XNU `root device selected md0` 契约闭环；随后在 `bsd_init: vfs_mountroot → calling setconf → IOFindBSDRoot` 循环，无 panic、无异常寄存器。
- 原因不是 RAMDisk/ADT/`rd=md0` 配置错误，而是 lafa `ci-build` source-only 内核没有可用的 `vfc_mountroot` 文件系统驱动：
  - lafa 二进制未定义 `_mockfs_vfsops`/`_hfs_vfsops`/`_apfs_vfsops`，`__PRELINK_*` vmsize=0；
  - `source_only=true` 按上游 `scripts/unixnu/kernel.py:107-127` 不链接 Apple prelinked kext/根文件系统；
  - fairlady/lafa 原 defconfig 均未开启 `CONFIG_XNU_SOURCE_MOCKFS`。
- `scratch-data.img` 实测为标准 HFS+（4 MiB、`H+`、block_size 4096、1024 blocks、fsck OK、空根目录），但 source-only 无 HFS+ 驱动；`rd=md0` 路径下 `IOFindBSDRoot` 直接选 `md0`，不依赖 IOMedia `Content=Apple_HFS`，因此调 `Content`/root 参数无济于事。
- fairlady 正式构建配置已补 `CONFIG_XNU_SOURCE_MOCKFS=y` 与 `board.toml [kernel].archives += "build-mockfs-fixture.py"`，详见 `docs/fairlady-rootfs-driver.md`。**现有 lafa 二进制仍无法运行时启用 mockfs**；但 GitHub Actions `xnu.yml` run 7（50357371284，commit d7f67c7）已产出正式 fairlady source-only + mockfs `kernel.macho`（21,553,400 B sha256 `86064b5a9fca0d3232c843c697f6075445dce44b07f0665ec50f5e514beaad0b`，含 `_mockfs_vfsops`/`_mockfs_mountroot`，无 `_hfs_vfsops`/`_apfs_vfsops`）及 `mockfs-fixture/launchd.macho`（51,504 B sha256 `8e6cb803…79a0`），已打包 `v14/Mu-fairlady-payload-v14.img`（33,554,432 B sha256 `e04038c9…dc05`），待实机 boot → stage → oem ramdisk 验证；未实机前不推断越过 `vfs_mountroot` 或进入 launchd，mockfs 仍只作诊断根、不计正式验收。


## 6. v15 AMFI NULL 修复、Actions run 9 与 payload（2026-12-19）

- v14 实机已越过 `vfs_mountroot`/`IOFindBSDRoot` 并进入 `exec_load_machfile`，停在 `_accelerate_entitlement_queries+0x1c`（`_amfi=NULL`，`FAR=0x1a0`）；属 `X7-AMFI` 分支，不是根挂载/内存/ADT 失败。
- 静态核对（pinned XNU `d8b80295…`）：`libkern/amfi/amfi.c` 中 `amfi = NULL`，仅 `amfi_interface_register()` 设置且树内无调用者；source-only 不加载 prelinked AMFI kext，故 `_amfi=NULL`。`accelerate_entitlement_queries()` 在 `CODE_SIGNING_MONITOR=0` 下无条件解引用 `amfi->OSEntitlements.adjustContextWithoutMonitor`，上游 UniXNU 无现成 stub/补丁。`ubc_cs_blob_add()` 入口置 `*ret_blob=NULL`，`accelerate` 非 0 会 `goto out` 清理并 zfree，调用方不得使用未初始化输出；本修复令 `amfi==NULL` 时提前 `return 0`，跳过 OSEntitlements 加速，`csb_entitlements` 保持 NULL（树内无 setter，只能由 AMFI kext 设置），blob 校验与发布语义不变。同时 guard `cs_blob_cleanup`、`csblob_invalidate_flags`、`IOTaskHas*Entitlement`/`IOTaskGetEntitlement`、`IOUserClient::copyClientEntitlement`，避免二次空指针。
- v14 fixture 关系：`launchd.macho` 51,504 B sha256 `8e6cb803…79a0` 是 `launchd-static.macho`（32,968 B sha256 `707455cb…82e7`，无签名）经 vtool/adhoc codesign 的副本，含 `LC_CODE_SIGNATURE`（offset 32976，size 18528，cdhash `cb8de817…1037`，flags 0x2，无 entitlements/DER slots）；`trustcache.bundle` 56 B sha256 `1e692fa6…fabb6` 仅含该 cdhash 1 条 entry；`trustcache.json` 449 B sha256 `4178956b…b695`；`addresses.json` 203 B 是 `nm` 符号地址表。没有 trustcache sidecar **不是** panic 触发条件：带 `LC_CODE_SIGNATURE` 的 Mach-O 无论是否安装 sidecar 都会进入 `ubc_cs_blob_add`→`accelerate_entitlement_queries`；且 trustcache 路径本身依赖 `amfi->TrustCache`，在 `amfi==NULL` 时不能替代 AMFI bridge。
- 新增 `patches/xnu/zzzzzz-fairlady-amfi-null-guard.patch`（4 文件：`bsd/kern/ubc_subr.c`、`bsd/kern/kern_cs.c`、`iokit/bsddev/IOKitBSDInit.cpp`、`iokit/Kernel/IOUserClient.cpp`），加入 `build-xnu-4k-baseline.sh` LATE_PATCH 反向检查列表以适配两遍构建；`test-upstream.py` 增加 bundle 断言（3 tests OK），`xnu.yml` 增加 `Verify source-only AMFI guard` 检查 patch 及 `kernel.macho` 内标记字符串。
- Actions：run 8（50439134769，commit 5fc671b）失败，`--log-failed` 9,996 B sha256 `f3a8fca7…658f`，原因是第二遍构建 patch loop 中未先反向 AMFI guard 导致 native-4k patch 反向检查失败；修复为 commit 2a231ce（bundle sha256 `21d7dcca…96e9`，209,514 B）后 run 9（50441028813）成功。
- run 9 artifact `fairlady-xnu-9` 16,364,379 B；`kernel/kernel.macho` 21,553,512 B sha256 `cc5f85fa84ddac2e130d4c3d1e421f153e1e4f734e6215b2d96c01d0bff102f3`，xnu commit `d8b80295118ef25ac3a784134bcf95cd8e88109f`，Mach-O arm64 ncmds 25；含 `_mockfs_vfsops`/`_mockfs_mountroot`/`_mockfs_vnodeop_opv_desc`，无 `_hfs_vfsops`/`_apfs_vfsops`；含 AMFI 标记字符串，`_accelerate_entitlement_queries` 0xfffffff00774810c 处 `+0x18 cbz x8,+0x48`（x8=_amfi），`+0x48` 打印标记，`+0x54 mov w0,#0` 返回；fixture 哈希与 run 7 一致。
- v15 payload：`v15/Mu-fairlady-payload-v15.img` 33,554,432 B sha256 `c07e0507a6c6c44c0c0aa66e715bb80718c8c25cf75d8064929d57b3bd6ef879`；manifest 1,736 B sha256 `9878aec6…4126`（`diagnostic_kernel=true`、`official_fairlady_build=false`、`hardware_tested=false`）；ADT 11,308 B sha256 `98627e67…d07c`（RAMDisk=16 zero bytes、vmm-present=1、kernel-ctrr-to-be-enabled=0）；manifest/SHA256SUMS 6/6 PASS。v15 已于 2026-12-19 实机测试，见 §7（构建期 manifest 保留 `hardware_tested=false`，实机结果以 `v15/v15_result.txt` 与 `porting.toml` 为准）。

## 7. v15 实机结果（2026-12-19，mockfs 早期诊断里程碑）

- v15 使用 v11 `Mu-fairlady.img`（3,309,568 B sha256 `91974f65…c494`）走 `fastboot boot → fairlady-uefi（27.3 s）→ stage Mu-fairlady-payload-v15.img（33,554,432 B sha256 `c07e0507…ef879`，OKAY 1.171 s）→ oem ramdisk（OKAY 0.035 s）`，未 flash/erase/format/UFS 写、未改厂商 PE32；主机日志 `v15/fastboot_v15.log` 8,008 B sha256 `cf0775db…9155`。
- 主机 oem log 在标签 0p0s..9p0s 共 7 份均 502 B sha256 `5c158083…5a4`，只含 UEFI/fastboot 侧（`payload volume published (33554432 bytes)`、`payload volume published after 640 ms`、`fairlady: \EFI\UniXNU\unixnu.toml on volume 2`、`loading \EFI\UniXNU\UniXNU.efi (95232 bytes)`、`DARWINBOOT: loader v2 installed EL1`）；OEM screenshot 0p0s..6p0s 为 UniXNU 菜单倒计时 10→2 s（完整 BMP 各 9,630,774 B），9p0s 抓取截断 3,145,728 B；10.46 s 后 `fairlady-uefi` 从 USB 消失，之后 fastboot/adb 均空。
- 用户拍屏 `v15/v15_screen_photo.jpg`（3024x4032，1,218,576 B sha256 `e2293501…2e0b9`；转录 `v15/v15_screen_photo_text.txt` 4,438 B sha256 `f66f6e33…bfd8`；结果 `v15/v15_result.txt` 7,824 B sha256 `d8821135…69a7`）：BootProgress 控制台行满后归 `LOG_TOP=4` 环形回绕，顶部块为较晚输出、底部块为较早输出（顶部状态行 `ROOT setconf returned`）。较晚块：`chosen ramfile probe/returned=0` → `RAMDisk property value=0` detail `present` → `root device selected value=0x0000000010000000` detail `md0` → `setconf returned value=0` detail `md0` → `[XNU] bsd_init: vfs_mountroot` → `vfs_mountroot enter` → `vfs_mountroot mounted; authentication pending` → `calling VFS_ROOT/devfs_kernel_mount/siginit/bsd_utaskbootstrap/mountroot_post_hook` → `bsd_init: done` → `bsd_init: bsd_do_post - done` → `load_init_program enter` → `exec_load_machfile enter/returned` → `exec_process_signature enter` → `exec_process_signature accepted`。较早块含 `bsd_init: calling skywalk_init…setconf` → `[ROOT] setconf enter` → `IOFindBSDRoot enter` → `IOBSD resource wait 0x1e` → `IOBSD resource ready 0` → `root selection value=0` → detail 尾部 `…d0`（曲面裁切）。
- 分流：已越过 v14 的 `_amfi==NULL → _accelerate_entitlement_queries+0x1c ldr x8,[x8,#0x1a0]`（FAR=0x1a0）panic；AMFI NULL guard 生效，mockfs 根挂载、`bsd_init`、`exec_load_machfile` 与 launchd Mach-O 签名处理返回 accepted。照片无 `XNU PANIC`/data abort/`Failed to mount root device`/`boot refused`/`HALTED`/异常寄存器/X0–X7，也无 launchd 日志或界面；最新可见行是 `exec_process_signature accepted`，不能证明 launchd/early userland 已运行，也不能排除其后的无日志挂起或异常；**仍属 mockfs 早期诊断里程碑，不计正式验收**。


## 8. v16 可观测 EL0 fixture、Actions run 11 与实机（2026-12-19）

- v15 fixture 静态核对：`v15` payload 内 `launchd.macho` 51,504 B sha256 `8e6cb803…79a0`（其无签名静态源 `launchd-static.macho` 32,968 B sha256 `707455cb…82e7`），`LC_UNIXTHREAD` entry `0x100000380 = _start`；反汇编入口先 `getpid`（x16=20）保存返回值，再 `sysctl(HW_PAGESIZE=6,7; x16=202)` 保存返回值，随后 `_checkpoint: b .` 无限自跳转，**没有 console write、没有 exit/返回**。因此即使 `exec_process_signature accepted` 后真正执行，v15 也不会有 launchd 日志/界面；不是 stub return。`trustcache.bundle` 56 B sha256 `1e692fa6…fabb6`、`trustcache.json` 449 B sha256 `4178956b…b695`、`addresses.json` 203 B sha256 `1266ff4c…9e25` 与 v15 签名 launchd 对应；v15 ADT 仅有 RAMDisk 槽、无 TrustCache 槽/sidecar，仍进入 accepted，说明 sidecar 不是越过 v14 AMFI panic 的必要条件（带 `LC_CODE_SIGNATURE` 的 Mach-O 即走 `ubc_cs_blob_add`→accelerate）；DarwinBoot 契约仍要求 sidecar 与 ADT `/chosen/memory-map/TrustCache` 16 零占位成对出现。
- v16 fixture：新增 `tools/fairlady-userland-probe.S` 与 `tools/build-fairlady-observable-fixture.py`，生成静态 ARM64 adhoc signed `launchd.macho` 51,536 B sha256 `6be11c2f72c21ba996d893eb4aa539b1cba453de92944f8ea362d8cdc1722d95`（entry `0x100000380=_start`，cdhash `ea4bc913ea73d0eab4c0a5014cab1d43696f2e4a`，CodeDirectory 4096，`LC_CODE_SIGNATURE`；`launchd-static.macho` 33,008 B sha256 `4c1d3351…a361`）。入口依次 `write(1,"V16-USERLAND-OK\n",16)`（x16=4）、`open("/dev/console",O_WRONLY=1)`（x16=5）、成功则 `write(fd,marker,16)`、随后 `exit(22)`（x16=1, x0=22, `svc #0x80`, `brk #0x16`），`_checkpoint: b .` 仅在异常后不可达；镜像含 marker 与 `/dev/console` 各一次。`trustcache.bundle` 56 B sha256 `972d3687…cc95`（v2/1 module/1 entry，hash 校验通过）、`trustcache.json` 566 B sha256 `2b219dc7…1e8ff9`、`addresses.json` 206 B sha256 `18a4bb0a…c97138`、`fixture.json` 580 B sha256 `a4946417…4b9508`。
- Actions 失败闭环：run 10（50448450388，commit `5d988b7`）在 fixture 构建步骤失败，原因是 builder 对汇编源做字节级 `MARKER` 检查时未考虑 `.ascii` 转义；`--log-failed` 原文 2,265 B sha256 `51ec4fd6…ee39f` 已存入 `v16/run10-log-failed.txt` 并写入 `porting.toml`；verify 步骤被前置门禁拦住，未绕过。修复为检查汇编源文本 `.ascii "V16-USERLAND-OK\n"` / `.asciz "/dev/console"`（commit `aae4b7aca6ea4964f1c6ea250aded7ba1b346e65`）后 run 11（50450475146）成功，所有 verify 门禁通过。
- run 11 artifact `fairlady-xnu-11`：`kernel/kernel.macho` 21,553,512 B sha256 `dae8688b1a1e4086e9d77e3b2b86d43219474ebda6da51eed9a9e0b565bf2d97`，xnu commit `d8b80295118ef25ac3a784134bcf95cd8e88109f`，ncmds 25，含 `_mockfs_vfsops`/`_mockfs_mountroot`/`_mockfs_vnodeop_opv_desc`，无 `_hfs_vfsops`/`_apfs_vfsops`；含 AMFI 标记字符串，`_accelerate_entitlement_queries` `0xfffffff00774810c` 处守卫仍在（`cbz x8,+0x48 → mov w0,#0`）。v16 payload `v16/Mu-fairlady-payload-v16.img` 33,554,432 B sha256 `331643908493385bf0bd6e955d34277a015317f32981e539af8fb47ce4b8edfc`；manifest 2,236 B sha256 `fca96b2f1ceef910566a5f3503fb04610bc840370d7efdd8297bb03981624a41`；ADT 11,360 B sha256 `dd466ea2affab2ab28e66d732037fdb97699522c801d5af3bee4771163945267`（RAMDisk 与 TrustCache 各 16 零占位）；`unixnu.toml` 336 B sha256 `7ca83630…0d0f`；`SHA256SUMS` 7/7 OK。`build-fairlady-payload.py` 新增 `--trust-cache`，校验 v2 bundle 并安装 `EFI/UniXNU/Payloads/kernel.macho.trustcache`，ADT 同步增加 TrustCache 槽并拒绝 sidecar/ADT 不一致。
- v16 实机（2026-12-19 14:08:45–14:10:22，Windows 主机）：v11 `Mu-fairlady.img`（sha256 `91974f65…c494`）`fastboot boot` OKAY 0.266 s；`fairlady-uefi` 36.9 s 出现；`fastboot stage` v16 OKAY 0.932 s；`fastboot oem ramdisk` OKAY 0.035 s（host 记录返回值相隔约 30.1 s，输出含 `< waiting for fairlady-uefi>`）；返回后 0.00 s `fastboot devices` 即空，主机 0 份 oem log/0 张 oem screenshot（全部抓取 skipped），最终 adb/fastboot 均空；`v16/fastboot_v16.log` 2,843 B sha256 `d0b7ecd3…435f0`；无 flash/erase/format/UFS 写。
- 用户拍屏 `v16/v16_screen_photo.webp`（1,307,632 B sha256 `b74e8d85…22c12`；jpg sha256 `97790bb7…0232d`；转录 `v16/v16_screen_photo_text.txt` sha256 `534c4c5a…6983`；结果 `v16/v16_result.txt` sha256 `de2c5c02…e7b`）：状态行 timer `…1e62`（v15 为 `…174f`，新启动），RAMDisk present → root device selected `0x10000000` (`md0`) → `vfs_mountroot mounted; authentication pending` → `bsd_init: done` → `bsd_do_post - done` → `load_init_program enter` → `exec_load_machfile enter/returned` → `exec_process_signature enter/accepted`；最新可见行仍为 `[XNU] exec_process_signature accepted`。
- 受限结论：v16 越过 accepted，但屏幕**未见 `V16-USERLAND-OK`、未见 `initproc failed to start / exit status 22` panic、未见新寄存器转储**，无 launchd 日志/界面。因此本次不能证明 EL0 fixture 实际执行，也不能区分 exec 后内核未返回 EL0、fixture 卡在 write/open/console 路径、write 未到 BootProgress 或 fixture 未执行；不推断 launchd/early userland 成功。v16 仍 `diagnostic_kernel=true`、`official_fairlady_build=false`，属 mockfs 早期诊断，不计正式验收；下一阶段见 `porting.toml` 的 v17 无依赖 EL0 探针与 host 捕获窗口改进待办，保留正式 rootfs/prelink/APFS/HFS+/trustcache 与 K90 checklist 待办。


## 9. v17 裸 exit(22) EL0 探针与实机硬证据（2026-12-19）

- 目标：v16 只到 `exec_process_signature accepted` 且无 EL0 可观测输出；v17 改为最小无依赖探针，入口直接 `mov x0,#22; mov x16,#1; svc #0x80; brk #0x17`（后接 `_checkpoint: b _checkpoint`），不调用 `write`/`open`/`/dev/console`/libc，使 `exit(22)` 生效时 XNU 必然以 `initproc failed to start … exit status 22` panic 给出硬证据。
- 内核返回用户态标记（C 层 `boot_progress.h` 宏；bootstrap pass `XNU_BOOT_PROGRESS=0` no-op，最终 pass 真调用，不改 `locore.s`）：新增上游 `patches/xnu/zzzzzzz-fairlady-userland-return-trace.patch`（1,388 B sha256 `a3e0de52…faf`），在 `bsd_init.c` `load_init_program(p)` 返回后、`ast.c` `bsd_ast` 返回与 `ast_taken_user` 返回 locore 前、`sleh.c` `thread_exception_return` 进入处，以及 `BootProgress.c` 的 `proc_exit`、EL0 BRK/abort 处理处加标记。
- fixture 构建（`tools/fairlady-userland-probe.S` + `build-fairlady-observable-fixture.py`）：`launchd.macho` 51,440 B sha256 `90b0fb52b32f79a1674b99a3ed69866439eaae94747d65712864ccb7b5bbdb64`，arm64 MH_EXECUTE，`LC_UNIXTHREAD` entry `0x100000380 = _start`，`LC_CODE_SIGNATURE` dataoff=32912 datasize=18528，cdhash `c26636e2b97eead194bcd91072fd807f7f75ab5a`；入口 16 字节 `c00280d2300080d2011000d4e00220d4`；`.data` 仅验证用 marker `V17-EL0-EXIT-22\n`（16 B，出现 1 次），无 `/dev/console`。trustcache.bundle 56 B sha256 `3e9ffcb8…f3e7`。
- Actions run 12（50455707044，job 155683670193，commit `6e53f31357c94fe895b46f760eb580d331cd5aa2`，24m12s）success；`gh-run-12/kernel/kernel.macho` 21,553,512 B sha256 `9e2f68e3844f4d037e5f7ffe117f103ea7256c3e4009c88f121758f09b6cdd59`，含 `_mockfs_vfsops`/`_mockfs_mountroot`/`_mockfs_vnodeop_opv_desc`（无 `_hfs_vfsops`/`_apfs_vfsops`）、AMFI NULL guard（`_accelerate_entitlement_queries=0xfffffff007748118`: `ldr x8,[_amfi]; cbz x8,+0x30 -> mov w0,#0`；非 NULL 保留原 `ldr x8,[x8,#0x1a0]; blr x8`）和全部 v17 标记字符串/符号。verify 未绕过。
- v17 payload：`v17/Mu-fairlady-payload-v17.img` 33,554,432 B sha256 `30ac5c68b3925d0c7eaa827618eead640e2674a27da592aafce7bd64c7c2c618`；manifest 2,184 B sha256 `316e00ad…6d1c6`（`diagnostic_kernel=true`、`official_fairlady_build=false`）；ADT 11,360 B `ee532d9b…136f`（RAMDisk+TrustCache 16 零占位）；payload-root `SHA256SUMS.txt` 7/7 OK。
- 实机（Windows 2026-12-19 15:10:00–15:10:56）：v11 `Mu-fairlady.img`（sha256 `91974f65…c494`）`fastboot boot` OKAY 0.264 s → `fairlady-uefi` 27.4 s → `stage` OKAY 0.931 s → `oem ramdisk` OKAY 0.035 s。返回后 0.00 s `fastboot devices` 空，主机 0 份 oem log / 0 张 oem screenshot；轮询 1.79 s/7.02 s 短暂重现 `fairlady-uefi` 但固定采集点 1.8 s/8.2 s 未命中。`fastboot_v17.log` 3,050 B sha256 `02ec7246…659b`。
- 拍屏 `v17/v17_screen_photo.webp`（1,441,506 B sha256 `a45dac1e…1a86`）与 `v17_screen_photo_2.webp`（221,990 B sha256 `2631da45…8327`）显示 **XNU PANIC**：
  - MESSAGE：`initproc failed to start — no exit reason available — (signal 0, exit status 22 )`
  - `last stage: v17 proc_exit observed`；caller `0xfffffff007a23d2c`（在 run 12 `kernel.macho` 符号表精确解析为 `_proc_exit.cold.1 + 0x0`）
  - RECENT STAGES（oldest first）：`exec process signature enter` → `exec process signature accepted` → `v17 load_init_program returned` → `v17 ast_taken_user bsd_ast returned` ×2 → `v17 ast_taken_user return_to_user` ×2 → `v17 proc_exit observed`
  - SP `fffffff9a2ec76e0` FP `fffffff9a2ec7770`；DAIF `0000000000000200` reason `0`；options `0x20`；SCTLR_EL1 `0x000000003454599d`；TCR_EL1 `0x00000022a51a251a`；TTBR1_EL1 `0x00000008c15a1000`；No fatal exception recorded before this panic；poll 2 timer 0x14c；底部 `HALTED: no software reboot`。
  - 未见 `v17 EL0 breakpoint (BRK)`/`v17 EL0 abort`/ESR-FAR-ELR 异常转储；8 槽 RECENT STAGES 未见 `v17 thread_exception_return enter`（返回用户态由 `ast_taken_user` 路径标记证明）；原始 `V17-EL0-EXIT-22` 未打印（fixture 无 write/open，属设计预期）。
- 结论（证据边界）：v17 越过 `exec_process_signature accepted`，命中 `load_init_program returned` / `ast_taken_user return_to_user` / `proc_exit observed`，裸 `exit(22)` 生效并触发 `initproc failed to start exit status 22` panic——**硬证据证明最小 mockfs EL0 探针已实际执行**；但只证明探针，不证明 launchd/dyld/正式根/正式 userland，仍 `diagnostic_kernel=true`、`official_fairlady_build=false`，不计正式验收。完整记录见 `v17/v17_result.txt`、`v17/v17_screen_photo_text.txt`、`v17/PROVENANCE.txt` 与 `porting.toml`。
