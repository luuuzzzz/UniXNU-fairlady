# v68：内核在 RAM-only APFS Data 预置 MobileGestalt 缓存并完成单次 RAM-only 实机（FBSDisplayMode 断言未复现，SpringBoard 仍早退）

- 日期：2026-12-22（UTC；实机运行 2026-12-22T23:33Z 起）
- 设备：OnePlus 15T fairlady（PLZ110 / SM8850，16GB RAM，AA616_P_7_A0020 1216×2640，synaptics-s3910，Flyme 12.7 基线）
- 模式：**仅 RAM-only**（`fastboot boot Mu-fairlady-v68.img` → `fairlady-uefi` → `fastboot stage payload` → `oem ramdisk`；CPU0 常驻 loader + CPU4 跑 XNU）
- 约束遵守：未写 UFS/GPT、未重分区、未重写 unixnu/NVRAM、未 flash/erase、未持久化 set_active、未改厂商 PE32、未手改 `kernel.json`/`payload.json` 资格、未跳过或弱化任何 fail-closed 门禁。
- 结论先行：**v68 已完成 CI 构建、payload verify 与唯一一次 RAM-only 实机（run-v68.ps1 rc=0 elapsed=182.4s）。MG 缓存预置在内核侧写入/回读成功：`W68=1 e=0 p=5 b=8806 s=8806 r=1`；120s 窗口 panic=0，94 份 live-log 中未再出现 v67 的 4 次 `FBSDisplayMode cannot be configured as requested` BRK 断言，也未检出 BRK/V61BRK 记录。屏幕不再是 V31 LOGO MODE 占位：2.0s 首帧为 ultra-early marker，17.2s 起为黑底白色小转圈 + 底部诊断条；32.3s 之后主画面静止（仅底部计数更新），不是真实锁屏/桌面，触控未验证。SpringBoard 已 spawn（pid 223，+26.309s）但在 +28.168s 以 rv=f、exit reason namespace=2 code=0xf 退出；backboardd 两次 rv=6 退出（XR ns=2 code=6），chronod 在 +31.012s rv=9 退出。当前阻塞转为 SpringBoard/backboardd 早退与正式 UI 接管。**

## 1. 本轮目标与假设

v67 已确认：SpringBoard ×3 + chronod ×1 在 `FBSDisplayMode cannot be configured as requested` 断言，均拿到 `(1206x2622/0)`、`preferredScale=0`；`display-scale` 从未被 IOKit 请求，`screen-parameters` getter 未执行，唯一一次 `/chosen/display-rotation=0` 读取来自 `MobileGestaltHelper`。

v68 的最小假设：`CADisplayMode -[CADisplayMode preferredScale]`（`0x183f47ef8`）在私有槽为 0 且 bit4 置位时，调用 `MGGetFloat32Answer("main-screen-scale", 2.0)`；该 key 在 MG 表中为 type=7（float）、cache slot `0x1ca`（458）、getter `0x1b22b1c24` 本地 fastpath。若 MG 进程内缓存先加载一份合法的 `com.apple.MobileGestalt.plist`（CacheVersion=23G90、CacheUUID 匹配、CacheData 长度 6309、slot 458 float=3.0 且 valid=1），则 `MGGetFloat32Answer` 缓存快路径直接返回 3.0，使 `preferredScale` 0→3，从而让 FBSDisplayMode 走非零分支通过 validityCheck。

## 2. 代码修改与静态取证（实现 commit bcc1e95）

- 分支 / fork：`bringup/m0-build-chain` / `luuuzzzz/UniXNU-fairlady`（仅 VM 真源 commit/push）
- 实现 commit：`bcc1e95c36fdf9d172d809288b995cbb5980166`（3 files，+497）
- 新补丁：`xnu12377/patches/0029-fairlady-v68-mg-cache-preseed.patch` 442 行 / 12,127 B，SHA-256 `1e47f21b6018a8a7f6f55068c83e59a156193b9b8ceb86d60141812bb49a316e`；`git apply --check` 通过。
- 实现要点：
  1. `bsd/kern/kern_exec.c` 的 `load_init_program` 在 `fairlady_v54_prepare_owner_data()` 之后、exec `/sbin/launchd` 之前调用 `fairlady_v68_prepare_mg_cache()`（新增 `<sys/fcntl.h>`）。
  2. 目标路径（RAM-only APFS Data 上）：`/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist`。
  3. 逐级 `mkdir` → `vnode_open(O_CREAT|FWRITE|O_TRUNC|O_NOFOLLOW, 0644)` → 写 8,806 B XML（367 B head + 8,412 B base64 + 27 B tail）→ `vnode_close` → `FREAD|O_NOFOLLOW` 重开 → `vnode_getattr` 校验尺寸 8,806 → 读前 16 B 校验 `<?xml version=`。
  4. 内嵌 6,309 B CacheData raw 的 21 块 48-byte base64 表（`fairlady_v68_b64_48`）：`CacheVersion`=`23G90`，`CacheUUID`=`89FC2129-F3A9-4A89-A692-030004C25826`，`CacheExtra={}`，`CacheData` slot 458（`0x01ca`）为 IEEE754 float `3.0` 且 valid=1（`CacheData` 内偏移 `0x0e50 + 2 + 0x01ca = 0x40`，valid 偏移 `0x15e8 + 0x01ca = 0x17b2`）。
  5. 分阶段遥测：phase 1 mkdir / 2 open / 3 write / 4 close / 5 readback；在 v61 note 追加 ` V68=<ok>,<err>,<phase>,<file_size>,<readback>`，独立 live ring `V68 W68=<ok> e=<err> p=<phase> b=<bytes> s=<size> r=<readback>`（stage 6840）。
- 门禁接线：
  - `tools/build-fairlady-xnu12377.sh`：0029 partial-state guard、apply、V68 marker grep 与源码检查。
  - `.github/workflows/xnu.yml`：0029 文件存在/大小/marker 校验、built-binary `FAIRLADY XNU V68 MG_CACHE` 断言等；原有 0017–0028 门禁与 built-binary 检查未删改。
- 静态门禁（`v68/static-checks.log`，747 B，SHA-256 `485821a17907597e50f63247a767c7bb763ae75cee63071cdc8f4bd1d68804c4`）：`bash -n` OK；PyYAML safe_load `xnu.yml` OK；17 项 marker/gate 全 OK；`git diff --check` OK；C 单测 6,309 B raw→21 块 base64 8,412 B 与 Python `base64` 一致。
- 静态关键结论（沿用并已从 artifact 二进制 strings 复核）：
  1. MG 表基址 `0x1f1e4be38`，stride 160：`main-screen-scale` idx 562 flags `0x000c` cache_idx `0x01ca`(458) type=7(float) getter `0x1b22b1c24`；`screen-parameters` idx 918 flags `0x000e` type=1(CFData) getter thunk `0x1b22cabac`→`0x1b22ba89c`。旧混淆串 `SNfDJgQFV2Xj7+WnozcJPw`（cstr `0x1b231c187`）**不是** `main-screen-scale` 实际来源；`screen-parameters` 实际 key 串 `oBbtJ8x+s1q0OkaiocPuog`（cstr `0x1b231963d`，CFString `0x1f1ead7c0`）。
  2. MG loader `0x1b22a9c44` 校验：根 dict `CacheExtra` 非空、`CacheVersion` CFEqual `23G90`、`CacheUUID` CFEqual `89FC2129-F3A9-4A89-A692-030004C25826`、`CacheData` 长度 `0x18a5`(6309)；`memcpy` 到 `0x1eccf0000+0xe18` 后 `0x1b22f2eb4` 清 flags bit3==0 或 type mask `0x71f`（保留 type7/flags bit3==1 slot458）→loaded=1；`__MGWriteCache 0x1b22f2240` 掩码 `0x71f` 不含 type7；`__MGRebuildCache 0x1b22f2b94` 经 `0x1b22af4e4` 返回1 跳过重建。
  3. `CADisplayMode -[CADisplayMode preferredScale] 0x183f47ef8`：私有字段 `+32` 非 0 直接返回，否则 bit4 读 `main-screen-scale` 调 `MGGetFloat32Answer`，返回 0.0 则 preferredScale=0。FBSDisplayMode validity：`preferredScale==0` 且主屏 scaleOverride=0.0 时必失败（`brk #0 @0x1a473ed60`）；`preferredScale=3` 走非零分支应通过，`1206x2622` 不需要等于 `1216x2640`。
  4. 显示端：annibale `MiniIOMobileFramebuffer.cpp` `gFBScale=0` 默认，仅 `!=0&&!=3` 改写 `/chosen display-scale` 和 `/product artwork-scale-factor`；`publishModes()` 无独立 scale/display mode 发布；`MiniFramebufferUserClient.inc` 无 GetScale。boot args 保持 v67：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`。

## 3. CI 结果（firmware success；xnu 由 runner 容量阻塞后最终获配成功）

### 3.1 firmware.yml

| 项 | 值 |
| --- | --- |
| run | `51118044397` / push `bcc1e95` |
| 结果 | **success** 2026-12-22 17:05:16Z→17:10:27Z（5m11s） |
| job / artifact | `build`；`fairlady-uefi-67` 1,492,616 B（artifact id `17572811770`） |
| 下载裸 FD | `v68/gh-firmware-51118044397/fairlady-uefi-67/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd` 3,145,728 B SHA-256 `7c5cfbe2106dd9f318faf17d71fa7e81c5dbf2754e2cc558707f6a48a7e49cba` |
| boot image | 沿用已验证 `v66/v67 Mu-fairlady-v67.img`（3,313,664 B SHA `2de26c5d…f13d0`），复制为 `v68/Mu-fairlady-v68.img`；`bcc1e95` 未改固件源码。 |

### 3.2 xnu.yml（先 runner-not-acquired，后获配 `macos-15-intel` 成功）

- 2026-12-22 17:05Z–22:56Z：GitHub hosted macOS runner 长时间未获配；所有失败 job 为 `conclusion=cancelled`、`steps=[]`，annotation 为 `The job was not acquired by Runner of type hosted even after multiple attempts`，属容量/基础设施问题，不是代码/门禁失败。尝试覆盖主分支 `bcc1e95`、`ci/v68-macos15-arm64`、`ci/v68-intel-b..f`、`ci/v68-macos26` 等；`macos-15-xlarge` 立即失败（账号 spending limit/支付）；`macos-14/13` 立即取消或 20min 取消。
- 最终成功：**run `51138885676`**，分支 `ci/v68-intel-b`，headSha `bcc1e95c36fdf9d172d809288b995cbb5980166`，run_number `101`，workflow_dispatch；获配 `macos-15-intel` job `158106881706`（runner `GitHub Actions 1000000410`），2026-12-22T18:40:28Z…23:19:56Z，**completed success**。元数据 `v68/ci/xnu-51138885676-success.json`（403 B，SHA `1c2f63709467b703c6d5f7a476a779f5d9e1262a58d10b1e97557a86bc7b4088`）。
- Artifact：`fairlady-xnu-101`（id `17603299880`，235,939,386 B，expired=false），下载 zip 到 `v68/gh-xnu-51138885676/v68-artifact.zip`，SHA-256 `7b32de23bf5434f53110bcee809ecddbc16bdf0d1903ea67fb335f9c9f78136f`；解压并归档：
  - `v68/kernel-v68.macho` 138,801,328 B SHA `76ef7be9e52fdf7ee849fd0fe196470d55fd7149cf2a4d99b69a54e6e978c439`；strings 可见 MG plist 路径、`V68=%u,%d,%u,%u,%u`、`V68 W68=...`。
  - `v68/kernel-v68.json` 15,342 B SHA `8043f2acebd0a6fd009e622d9c5f57598510578534f305869b72a9eddf00058d`；`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`（均由 CI 原样生成，未手改）。
  - CI 自带 payload 188,743,680 B（180 MiB）未采用；用 `--ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr --trust-cache v33/fairlady-trustcache.bundle --size-mib 160` 另行组装 160 MiB payload。
- 收尾：`ci/v68-macos26-intel` run `51168096848` 长时间停在 step8，已 `gh run cancel`；本地 watcher 已停止，避免继续占队列。

## 4. v68 产物与静态验证

| 文件 | 大小 (B) | SHA-256 |
| --- | ---: | --- |
| `v68/kernel-v68.macho` | 138,801,328 | `76ef7be9e52fdf7ee849fd0fe196470d55fd7149cf2a4d99b69a54e6e978c439` |
| `v68/kernel-v68.json` | 15,342 | `8043f2acebd0a6fd009e622d9c5f57598510578534f305869b72a9eddf00058d` |
| `v68/Mu-fairlady-payload-v68.img` | 167,772,160 | `c454eb8a6efdb01ea0b8a64fd9efe39921a19a8d8c87e136ea5dbcd1b124db3c` |
| `v68/payload-v68.json` | 2,093 | `5f5dd74c400f1aa8c52d125017afab72bcd7a26bced2cf1966f63a9abe00e3a4` |
| `v68/Mu-fairlady-v68.img` | 3,313,664 | `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0` |
| `v68/run-v68.ps1` | 11,887 | `1bcb453cc25f1a761fd650b22ea19473574ec17c07138591b620ef9073dac473` |
| `xnu12377/patches/0029-fairlady-v68-mg-cache-preseed.patch` | 12,127 | `1e47f21b6018a8a7f6f55068c83e59a156193b9b8ceb86d60141812bb49a316e` |

- `payload-v68.json`：adt 16,644 B SHA `db440328…c798`；ramdisk `owner-data-44gib.dbr` 逻辑 44 GiB / 编码 1,085,568 B；trustcache 3 modules/3708 entries；`kernel_args` 如 §2 所列。
- `python3 tools/verify-v38-final-payload.py --payload v68/Mu-fairlady-payload-v68.img --manifest v68/payload-v68.json --board board.toml --kernel v68/kernel-v68.macho` → `v68/verify-v68.log` 首行 `verified: true`，payload/kernel/adt/trustcache/ramdisk/fat_files 全部通过；组装日志 `v68/payload-build-v68.log`。
- `v68/run-v68.ps1`：仅 `fastboot boot` + `fastboot stage` + `oem ramdisk` + `get_staged live-log/screenshot` + `oem reboot`，无 flash/erase/UFS 写；payload 期望 SHA 已填 `c454eb8a…1b124db3c`，firmware 期望 SHA 仍为 `2de26c5d…f13d0`。

## 5. 唯一一次 v68 RAM-only 实机结果

### 5.1 启动/结束时间线

- Windows 实机目录：`C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v68\`；脚本 `run-v68.ps1`。证据打包为 `v68-windows-evidence.zip` 344,990 B SHA `59cc41eb28065338fc5a0c94d494f1462901bab981dcc35cdec4c03ba536da16`（106 文件），已回传 VM `v68/evidence-v68/windows/v68/` 并解压。
- 2026-12-22T23:33:37Z 启动；23:33:43Z `adb reboot bootloader` exit 0；23:33:51.9Z 见 bootloader（8.3s）；23:33:52.2Z `fastboot boot Mu-fairlady-v68.img` exit 0；23:34:19.5Z 见 `fairlady-uefi`（27.3s）；23:34:24.979Z `fastboot stage payload` exit 0；23:34:25.044Z `oem ramdisk` exit 0。
- 120.53s 发起 `oem reboot` exit 0；133.37s 观察到 Android ADB `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1` 回连；final fastboot=[]；`run-v68.rc.txt`: `run-v68 rc=0 elapsed=182.4s`。仅 RAM-only，无 GPT/UFS/unixnu/NVRAM 写。
- 采集：94 份 live-log（`v68_live_log_001_2p0s.txt` … `v68_live_log_094_119p3s.txt`）、8 张 BMP（1216×2640×24bpp，每张 9,630,774 B）、`fastboot_v68.log` 49,695 B、`run-v68.out.txt` 49,900 B、`run-v68.rc.txt` 29 B。末帧 094 4,667 B SHA `5e62d5f23f1fb28cdabb31ef9bce12b7675d31b645ea79d8b637c78f23668057`。

### 5.2 内核遥测：MG 缓存预置成功且无 panic

末帧 094（elapsed=118.185s）：

```
owner=1 heartbeat=19403 stage=479 stage_count=1454 panic=0 fault=5982 banner=0
screen_ready=1 fb=1216x2640 row=4864 elapsed=118.185s
stage_label=S6.30 XR 38 2 9
substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1
panic_reason=V68 W68=1 e=0 p=5 b=8806 s=8806 r=1
fault kind=0x00000000 result=0x0000000000000000 esr=0x0000000000000000 elr=0x0000000000000000 far=0 spsr=0 hk=5982 vf_ok=3925 vf_fail=195 fast_ok=1862 recover_ok=0
```

- `W68=1 e=0 p=5 b=8806 s=8806 r=1`：V68 路径到达 phase 5（写/关闭/重开/读回），文件字节 8806，读回 size=8806、header readback=1、err=0。94 份 live-log 全部 `panic=0`，没有 `panic=1`；`fault kind=0 result=0 esr=0`。`substage=1` 仍表示 OwnerData 挂载成功、AMFI selector6 命中（但 label 仍为早期诊断层留下的 `S6.28 AMFI Q6 launchd_cache_loader 1`，非实时进程态）。

### 5.3 断言结果（对比 v67）

- 对 94 份 live-log 全文检索 `FBSDisplay|BRK|assert|V61BRK|preferredScale`：命中文件数 **0**；无 `stage=667/668` BRK dump。
- v67 的 4 个独立 `FBSDisplayMode cannot be configured as requested : ... (1206x2622/0)` 断言（SpringBoard ×3、chronod ×1，ESR f2000000 PC=LR=1b4e1ad60）在 v68 未复现。
- 限制：v68 遥测没有直接打印 `preferredScale` 数值（如改为 `(1206x2622/3)` 的文本），因此只能如实写“validityCheck 断言不再出现、preferredScale=0 失败路径未触发”；不能把“数值已直接读回为 3”当作硬证据（需下一轮加 CADisplayMode/MG 返回值只读遥测确认）。同时 `screen-parameters getter` 是否执行、唯一 rotation 读取调用方仍无 v68 直接读数。

### 5.4 屏幕截屏（已目视 8 帧拼图）

- 8 张 BMP 均转为 JPG/拼图目视（`v68/evidence-v68/runtime/v68_screens_contact.jpg` 46,203 B SHA `31e90dab55304d779206f89964d36b937d1243c1a465ae6e2b8d367f81c853f4`；末帧 `v68_screen_085_107p9s.jpg` 64,299 B 也在 Windows/VM runtime 目录）。
- 2.0s 首帧：`FAIRLADY XNU V31 ULTRA-EARLY SCREEN MARKER` 诊断屏（不是最终 UI）。
- 17.2s 起：黑底 + 中央白色小转圈（spinner）+ 底部一行诊断计数条 `HK=5982 VFOK=3925 VFFL=195 VFR=0x00000000 FAST=1862 REC=0 FE=5982 PAN=0`，**不再出现 `V31 LOGO MODE S6.45 S6.27 SIGS_OK` 苹果标+进度条占位文字**。
- 像素差分：17.2s→32.3s 主区域（y<2500）有变化（spinner 区域 bbox `577,1289..639,1351`，1367 像素）；32.3s→47.4s→62.5s→77.7s→92.8s→107.9s 主区域像素完全一致（changed=0），仅底部诊断条 y=2508..2558 更新计数。即 32.3s 后画面不再动态刷新。
- 结论：**不是真实锁屏/桌面**，仍是启动阶段黑屏 spinner（可见的正式 UI 未接管、未动态渲染），触控未验证。

### 5.5 进程生命周期遥测（patch 0021 格式）

- 格式：`S6.29 SP <pid> <name>`（spawn 成功）；`S6.30 EX <pid> <rv_hex> <name>`（proc_prepareexit rv）；`S6.30 XR <pid> <ns> <code_hex>`（exit reason namespace/code）。
- 关键进程：
  - `EX 6 1 launchd`（+? early；pid 6 退出 rv=1）。
  - `backboardd`：`SP 62 backboardd` → `EX 62 6 backboardd` + `XR 62 2 6`；随后 `SP 152 backboardd` → `EX 216 6 backboardd` + `XR 216 2 6`（两次 rv=0x6，exit reason ns=2 code=0x6）。
  - `SpringBoard`：`EX 168 9 SpringBoard`（+26.044s，xpcproxy 阶段进程名变为 SpringBoard，rv=0x9）→ `SP 223 SpringBoard`（+26.309s）→ `EX 223 f SpringBoard`（+28.168s，rv=0xf）+ `XR 223 2 f`（exit reason ns=2 code=0xf）。即真正 spawn 的 pid 223 存活约 1.86s 后退出，远早于 120s 窗口结束，未持续运行到画面渲染。
  - `chronod`：`EX 103 9 chronod`（+31.012s，rv=0x9）；较早 `EX 168 9` 属 SpringBoard xpcproxy，非 chronod。
  - 进程表还看到大量服务在同一时期 `EX <pid> 9`（rv=9）或 `f`（rv=15），包括 tccd/locationd/linkd/passd/dasd/configd 等；`launchd` 后续状态与具体触发源尚未在遥测中体现。已确认 `backboardd` 两次 rv=6 exit reason ns=2 code=6；SpringBoard 一次 rv=f exit reason ns=2 code=f。
- 解释边界：`XR ns=2` 与 rv 一致（code = rv），看起来像信号/退出状态语义（6/9/f 分别可能为 SIGABRT/SIGKILL/SIGTERM），但 v68 没有用户态 stderr/OSLog/jetsam 文本，无法仅凭此断言是 watchdog、launchd 还是自身崩溃；下一轮必须补只读 exit-reason 解码与 SpringBoard/backboardd 失败文本（不可截断到 96 B）。

## 6. 当前阻塞点与下一最小动作

1. **当前阻塞**：v68 已跨过 v67 的 FBSDisplayMode validityCheck 断言（panic=0、无 BRK/FBSDisplayMode 文本），但 SpringBoard 仍无法持续运行：pid223 在 +28.168s 以 rv=f/XR ns=2 code=0xf 退出；backboardd 两次 rv=6 退出；chronod rv=9 退出；屏幕停在黑底白色转圈静态帧（32.3s 后无更新），不是锁屏/桌面，触控未验证。
2. **下一最小动作（v69，先静态后 CI 再最多一次 RAM-only）**：
   - 在 23G90 DSC/OS 根静态确认 SpringBoard/backboardd/chronod 退出的真实来源（launchd 的 exit reason/termination reason、watchdog/jetsam、缺失库/服务/XPC/entitlement/sandbox），优先读取 `osr_namespace=2`、code=0xf/0x6/0x9 对应文本与进程退出前最后的库/服务错误；
   - 增加只读遥测：在 proc_prepareexit 完整记录 exit reason description（不截断 96 B）、SpringBoard/backboardd 启动路径与父进程/退出状态，必要时核对 `FBSDisplayMode` 若再次触发时的完整 `(wxh/scale)` 文本与 `CADisplayMode preferredScale` 实际返回值（确认是否 3）；
   - 保持 RAM-only，不写 UFS/GPT/unixnu/NVRAM，不改厂商 PE32，不跳门禁；CI 成功 + 静态核对后再做最多一次实机，重点确认 SpringBoard/backboardd 不再早退、屏幕开始动态渲染/出现真实锁屏，触控仍按阶段 D 另做；
   - 清理/重排 CI：成功产物已归档，watcher 已停止；如继续用 CI，优先正常 `macos-15-intel`/`macos-26-intel`，避免再启动大量临时分支占队列。
3. **无需用户操作（当前）**：实机已自动 `oem reboot` 回 Flyme/ADB 正常，无需强重启/插机/拍照或授权；未写盘。

## 7. Git / 同步状态

- 代码 commit `bcc1e95c36fdf9d172d809288b995cbb5980166` 已推送 fork；此前 blocked 文档提交 `d351935`；本轮实机归档提交 `3a0c8ea`，随后 `7ccedfc` 纠正归档清单为实机实际 payload `c454eb8a…` 与 `payload-v68.json` `5f5dd74c…`（还原原始 payload/ADT，`verify-v68.log` 再次 `verified: true`），均已 push fork。大文件（macho/payload/img/zip/bmp/jpg）不入 Git，留在 VM/Windows 证据目录并用 SHA-256 清单同步；Windows `sync\` 18 个同步文件与 VM 逐项 SHA-256 MATCH，Windows 实机根目录 payload/firmware/run/log/末帧 JPG 也与 VM/归档一致。
- VM 证据：`v68/evidence-v68/windows/v68/` 106 个解压文件 + `v68-windows-evidence.zip`；`v68/evidence-v68/runtime/{runtime_result.json,v68-runtime-manifest.csv,v68_screens_contact.jpg,v68_screen_085_107p9s.jpg}`。
- 双端同步文件（VM↔Windows）以最终 `v68/evidence-v68/runtime/v68-runtime-manifest.csv` 与 `SHA256SUMS-v68.txt` 逐文件 SHA-256 核对；Windows 无 git 的环境限制仍记录为已知限制，不阻塞主线。

## 8. 硬约束（继续有效）

1. 不重写/修改 GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 set_active（除非用户明确批准回滚）。
2. 不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化任何 fail-closed 门禁；失败日志原样归档。
3. 每轮先静态核对/反汇编 + CI 成功，最多一次 RAM-only 实机；未实机观察前不写“已进锁屏/桌面可操作/触控可用”。
4. VM 是唯一 Git 真源；大文件不入 Git；双端同步必须逐文件 SHA-256 MATCH。
5. 自动暂停：需用户物理强重启/插机/进 bootloader/拍屏；需写 GPT/UFS/set_active；需改 PE32/绕门禁；已进真实锁屏需目视确认。
