# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v68 停点（CI 成功 + 单次 RAM-only 实机：断言消失，SpringBoard 早退）

更新时间：2026-12-23（UTC）· 实现 commit `bcc1e95c36fdf9d172d809288b995cbb5980166`，分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`；本轮为 RAM-only，未写 GPT/UFS/unixnu/NVRAM，未 flash/erase，未改厂商 PE32，未绕任何门禁。

## 1. 当前停点（v68 已构建、已单次实机、已归档）

- **一句话**：v68 已获配 `macos-15-intel` runner 构建成功（xnu run `51138885676`，run_number 101），payload verify `verified: true`；唯一一次 RAM-only 实机完成（`run-v68.ps1` rc=0 elapsed=182.4s，94 live-log + 8 BMP，120s panic=0，自动 `oem reboot` 后 Android ADB 回连）。关键结果：**内核 MG 缓存预置写入/读回成功 `V68 W68=1 e=0 p=5 b=8806 s=8806 r=1`；94 份 live-log 无 `FBSDisplay|BRK|assert|V61BRK|preferredScale` 命中，v67 的 4 次 `FBSDisplayMode cannot be configured as requested (1206x2622/0)` BRK 未复现。但 SpringBoard spawn（pid 223，+26.309s）后仅存活约 1.86s，在 +28.168s 以 `EX 223 f` / `XR 223 2 f` 退出；backboardd 两次 `EX ... 6` / `XR ... 2 6`；chronod `EX 103 9`（+31.012s）。屏幕 2.0s 为 ultra-early marker，17.2s 起为黑底白色 spinner + 底部诊断条，32.3s 后主区域像素静止；不是锁屏/桌面，触控未验证。**
- **下一阻塞**：SpringBoard/backboardd/chronod 早退根因（rv=0xf/0x6/0x9，XR namespace=2，无用户态 stderr/OSLog 文本），以及 v68 没有直接打印 `preferredScale` 数值（只能确认 validityCheck 失败路径未触发）。需 v69 先静态确认退出原因并补只读遥测，再做新一轮 CI + 最多一次实机。
- **实现 commit**：`bcc1e95c36fdf9d172d809288b995cbb5980166`（3 files，+497）：
  - `xnu12377/patches/0029-fairlady-v68-mg-cache-preseed.patch` 442 行 / 12,127 B，SHA-256 `1e47f21b6018a8a7f6f55068c83e59a156193b9b8ceb86d60141812bb49a316e`。
  - `tools/build-fairlady-xnu12377.sh`（0029 guard/apply/V68 marker gates）。
  - `.github/workflows/xnu.yml`（0029 文件/marker 与 built-binary V68 gates）。
- **v68 最小方案**：在 `kern_exec.c` 的 `load_init_program` 中，于 `fairlady_v54_prepare_owner_data()` 后、exec `/sbin/launchd` 前调用 `fairlady_v68_prepare_mg_cache()`，在 RAM-only APFS Data 上写入：
  `/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist`
  8806 B XML（`CacheVersion=23G90`、`CacheUUID=89FC2129-F3A9-4A89-A692-030004C25826`、`CacheExtra={}`、`CacheData` 6309 B 中 slot 458 `main-screen-scale` float `3.0` 且 valid=1），写/关闭/重开/读回校验（尺寸 8806、前 16 B `<?xml version=`）。
- **静态门禁**（`v68/static-checks.log` 747 B SHA-256 `485821a17907597e50f63247a767c7bb763ae75cee63071cdc8f4bd1d68804c4`）：`bash -n` OK；PyYAML safe_load `xnu.yml` OK；17 项 marker/gate 全 OK；`git diff --check` OK；base64 单测 6309 B→21 块 8412 B 与 Python 一致。
- **v68 静态取证要点**：
  1. MG 表 `0x1f1e4be38` stride160：`main-screen-scale` idx562 flags `0x000c` cache_idx `0x01ca`(458) type7(float) getter `0x1b22b1c24`；`screen-parameters` idx918 flags `0x000e` type1(CFData) thunk `0x1b22cabac`→`0x1b22ba89c`。旧混淆串 `SNfDJgQFV2Xj7+WnozcJPw` **不是** `main-screen-scale` 来源；`screen-parameters` 实际 key 串 `oBbtJ8x+s1q0OkaiocPuog`。
  2. MG loader `0x1b22a9c44` 校验根 `CacheExtra` 非空、`CacheVersion` CFEqual `23G90`、`CacheUUID` CFEqual `89FC2129-F3A9-4A89-A692-030004C25826`、`CacheData` 长度 `0x18a5`(6309)；`memcpy` 到 `0x1eccf0000+0xe18` 后清 flags bit3==0 或 type mask `0x71f`（保留 type7/flags bit3==1 slot458）→loaded=1；`__MGWriteCache` 掩码不含 type7；`__MGRebuildCache` 经 `0x1b22af4e4` 返回1 跳过重建。
  3. `CADisplayMode -[CADisplayMode preferredScale] 0x183f47ef8`：私有槽非0返回，否则 bit4 读 `main-screen-scale`，`MGGetFloat32Answer` 返回 0.0 则 preferredScale=0；FBSDisplayMode validity `preferredScale==0` 且 scaleOverride=0.0 时 BRK `0x1a473ed60`；preferredScale=3 走非零分支应通过。
  4. 显示端：annibale `MiniIOMobileFramebuffer.cpp` `gFBScale=0` 默认，仅 `!=0&&!=3` 改写 `/chosen display-scale` 和 `/product artwork-scale-factor`；`publishModes()` 无独立 scale/display mode 发布；`MiniFramebufferUserClient.inc` 无 GetScale；boot args 保持 v67（含 `fbwidth=1206 fbheight=2622 fbpitch=460`）。

## 2. CI 状态（已闭环）

| 项 | 结果 |
| --- | --- |
| firmware run `51118044397` | **success** 2026-12-22 17:05:16Z→17:10:27Z；artifact `fairlady-uefi-67`；裸 FD 3,145,728 B SHA `7c5cfbe2...9cba`；boot image 复用 `Mu-fairlady-v67.img` → `v68/Mu-fairlady-v68.img` 3,313,664 B SHA `2de26c5d...f13d0`（bcc1e95 未改固件源码） |
| xnu 早前尝试 `51121063703` / `51160338956` / `51136668159` / `51138885676` 等 | 17:05Z–22:56Z 全部 queued 或 `conclusion=cancelled`、`steps=[]`，annotation `The job was not acquired by Runner of type hosted even after multiple attempts` / 账号 spending limit；**属 runner 容量/基础设施，不是代码/门禁失败**。临时 `ci/v68-macos26-intel` run `51168096848` 在 step8 长时间卡住后已 `gh run cancel`，watcher 已停 |
| **最终成功 xnu run `51138885676`** | 分支 `ci/v68-intel-b`，headSha `bcc1e95c36fdf9d172d809288b995cbb5980166`，run_number `101`，workflow_dispatch；`macos-15-intel` job `158106881706`（runner `GitHub Actions 1000000410`）2026-12-22T18:40:28Z→23:19:56Z **success**；元数据 `v68/ci/xnu-51138885676-success.json` 403 B SHA `1c2f6370...b4088` |
| artifact `fairlady-xnu-101` | id `17603299880`，235,939,386 B，expired=false；下载 zip `v68/gh-xnu-51138885676/v68-artifact.zip` SHA `7b32de23...8136f`；`gh api run/jobs` 曾 404，gh run download 卡住，最终用 oauth token + curl --http1.1 API zip 拿到 |

- 成功命令摘要：`gh run list --repo luuuzzzz/UniXNU-fairlady --workflow xnu.yml --limit 10`、`gh run view 51138885676 --repo luuuzzzz/UniXNU-fairlady --json databaseId,headSha,headBranch,status,conclusion,runNumber,url,createdAt,updatedAt`、`gh run download 51138885676 -R luuuzzzz/UniXNU-fairlady -n fairlady-xnu-101 -D v68/gh-xnu-51138885676`（实际卡住后改用 API zip 下载到 `v68/gh-xnu-51138885676/v68-artifact.zip`）。
- 归档解压：`out/fairlady/kernel/kernel.macho` → `v68/kernel-v68.macho` 138,801,328 B SHA `76ef7be9e52fdf7ee849fd0fe196470d55fd7149cf2a4d99b69a54e6e978c439`；`kernel.json` → `v68/kernel-v68.json` 15,342 B SHA `8043f2acebd0a6fd009e622d9c5f57598510578534f305869b72a9eddf00058d`（`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`，CI 原样生成，未手改）；strings 确认 `FAIRLADY XNU V68 MG_CACHE` / `V68=%u,%d,%u,%u,%u` / `V68 W68=...`。

## 3. v68 产物、payload 与实机

### 3.1 产物

| 文件 | 大小 (B) | SHA-256 |
| --- | ---: | --- |
| `v68/kernel-v68.macho` | 138,801,328 | `76ef7be9e52fdf7ee849fd0fe196470d55fd7149cf2a4d99b69a54e6e978c439` |
| `v68/kernel-v68.json` | 15,342 | `8043f2acebd0a6fd009e622d9c5f57598510578534f305869b72a9eddf00058d` |
| `v68/Mu-fairlady-payload-v68.img` | 167,772,160 | `c454eb8a6efdb01ea0b8a64fd9efe39921a19a8d8c87e136ea5dbcd1b124db3c` |
| `v68/payload-v68.json` | 2,093 | `5f5dd74c400f1aa8c52d125017afab72bcd7a26bced2cf1966f63a9abe00e3a4` |
| `v68/Mu-fairlady-v68.img` | 3,313,664 | `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0` |
| `v68/run-v68.ps1` | 11,887 | `1bcb453cc25f1a761fd650b22ea19473574ec17c07138591b620ef9073dac473` |

- payload 组装命令（已执行，日志 `v68/payload-build-v68.log`）：
```bash
cd /home/user/build/unixnu-fairlady
python3 tools/build-fairlady-payload.py --kernel v68/kernel-v68.macho \
  --payload-root v68/payload-root --output v68/Mu-fairlady-payload-v68.img \
  --manifest v68/payload-v68.json \
  --ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr \
  --trust-cache v33/fairlady-trustcache.bundle --size-mib 160
python3 tools/verify-v38-final-payload.py --payload v68/Mu-fairlady-payload-v68.img \
  --manifest v68/payload-v68.json --board board.toml --kernel v68/kernel-v68.macho
```
- verify 结果：`v68/verify-v68.log` 首行 `verified: true`；adt 16,644 B SHA `db440328...c798`，trustcache 89,080 B SHA `ff0ed48a...ee1c`（3 modules/3708 entries），ramdisk 逻辑 44 GiB / packed 1,085,568 B；`run-v68.ps1` 已把 `__PAYLOAD_SHA256__` 替换为 `c454eb8a...1b124db3c`；旧 manifest 里 11,841 B/`59487f…` 是旧占位，需按 11,887/`1bcb…` 更新。
- CDN：run `https://aka.doubaocdn.com/s/uOAAHg4h2M`，payload `https://aka.doubaocdn.com/s/QDSegEx4VR`。

### 3.2 唯一一次 RAM-only 实机（Windows `C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v68`）

- 命令：`powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$dst\run-v68.ps1" *> "$dst\run-v68.out.txt"`；`run-v68.rc.txt`：`run-v68 rc=0 elapsed=182.4s`。
- 时间线：2026-12-22T23:33:37Z 开始；23:33:43 `adb reboot bootloader` exit 0；23:33:51.9 见 bootloader（8.3s）；23:33:52.2 `fastboot boot Mu-fairlady-v68.img` exit 0；23:34:19.5 见 `fairlady-uefi`（27.3s）；23:34:24.979 `fastboot stage payload` exit 0；23:34:25.044 `oem ramdisk` exit 0；120.53s `oem reboot` exit 0；133.37s 观察到 Android ADB `3B164G01TZH00000 device product:PLZ110 model:PLZ110 device:OP64DDL1` 回连；final fastboot=[]。**只有 RAM-only boot/stage/oem ramdisk/oem reboot，无 flash/erase/UFS/GPT 写。**
- 采集：94 份 live-log（`v68_live_log_001_2p0s.txt` … `v68_live_log_094_119p3s.txt`）、8 张 BMP（2.0/17.2/32.3/47.4/62.5/77.7/92.8/107.9s，每张 9,630,774 B）；`fastboot_v68.log` 49,695 B SHA `ebcc0d20...0674d`；`run-v68.out.txt` 49,900 B SHA `70cef53c...051e5`；`run-v68.rc.txt` SHA `b851d9d5...ffcc3`。
- 94 份 live-log **全部 panic=0**，无 panic=1；全文检索 `FBSDisplay|BRK|assert|V61BRK|preferredScale` 命中 **0**，无 stage 667/668。末帧 094 SHA `5e62d5f2...68057`：
  `owner=1 heartbeat=19403 stage=479 stage_count=1454 panic=0 fault=5982 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.185s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；`panic_reason=V68 W68=1 e=0 p=5 b=8806 s=8806 r=1`；`fault kind=0x0 result=0x0 esr=0 elr=0 far=0 spsr=0 hk=5982 vf_ok=3925 vf_fail=195 fast_ok=1862 recover_ok=0`。即 **v68 MG cache plist 写入/关闭/重开/读回成功（phase 5，bytes/size 8806，readback=1，err=0）**；但 `preferredScale` 数值本身没有直接遥测，不能声称直接读回 3。
- 进程生命周期遥测（跨 94 份日志去重，561 阶段条目、260 SP、229 EX、70 XR）：launchd `EX 6 1`；backboardd `SP 62`→`EX 62 6`+`XR 62 2 6`→`SP 152`→`EX 216 6`+`XR 216 2 6`；SpringBoard `EX 168 9`（+26.044s，xpcproxy 阶段名）→`SP 223`（+26.309s）→`EX 223 f`+`XR 223 2 f`（+28.168s，存活约 1.86s）；chronod `EX 103 9`（+31.012s）；多服务 28–31s 间以 9/f 退出；`substage` 仍停留在 `S6.28 AMFI Q6 launchd_cache_loader 1`。没有用户态 stderr/OSLog/jetsam 文本，无法仅凭 rv 断定是 watchdog/launchd/SIGTERM/SIGABRT。
- 屏幕：2.0s 帧 `FAIRLADY XNU V31 ULTRA-EARLY SCREEN MARKER`；17.2s 起为黑底中央白色 spinner（bbox 约 x=577..639,y=1289..1351）+ 底部诊断条（`HK=5982 VFOK=3925 VFFL=195 VFR=0x00000000 FAST=1862 REC=0 FE=5982 PAN=0`），**不再有 `V31 LOGO MODE S6.45 S6.27 SIGS_OK` 文字**。像素差分：17.2→32.3s 有 1,367 像素变化（spinner 转动），32.3→47.4/62.5/77.7/92.8/107.9s 主区域全为 0 变化，仅底部条更新。**不是锁屏/桌面，触控未验证。**
- Windows 实机证据：`v68-windows-evidence.zip` 344,990 B SHA `59cc41eb28065338fc5a0c94d494f1462901bab981dcc35cdec4c03ba536da16`（106 文件），CDN `https://aka.doubaocdn.com/s/3FKZpKSUXl`；VM 解压到 `v68/evidence-v68/windows/v68/`；VM 另生成 `v68_screens_contact.jpg` 46,203 B SHA `31e90dab...c853f4`、`v68_screen_085_107p9s.jpg` 64,299 B；Windows 同步有 `v68_screen_085_107p9s.jpg`。
- 归档与双端同步：VM commit `3a0c8ea` + 清单纠正 `7ccedfc` 已 push fork；Windows `sync\` 18 个同步文件与 VM 逐项 SHA-256 MATCH（`v68-sync-sha256.txt`）；Windows 实机根目录 `Mu-fairlady-payload-v68.img` `c454eb8a…`、`Mu-fairlady-v68.img` `2de26c5d…`、`run-v68.ps1` `1bcb453c…`、`fastboot_v68.log` `ebcc0d20…`、`run-v68.out.txt` `70cef53c…`、`run-v68.rc.txt` `b851d9d5…`、live-log 001 `e03efabf…`、live-log 094 `5e62d5f2…` 均与 VM/清单一致。

## 4. 下一步 v69（先静态，后 CI，再最多一次 RAM-only）

1. **静态定位早退**：在 23G90 DSC/OS 根核对 SpringBoard/backboardd/chronod 的 rv=0xf/0x6/0x9 与 `XR ns=2` 对应含义，确认是 launchd 退出原因、Jetsam/watchdog、SIGABRT/SIGTERM 还是首个缺失库/服务/XPC/entitlement/sandbox 路径；查 `SpringBoard` 启动后 1.86s 内最后调用/依赖。
2. **补只读遥测（不截断根因）**：proc_prepareexit 记录完整 exit reason 描述（≥256 B，不允许 96 B 截断）、parent pid、信号；记录 SpringBoard/backboardd 最后加载库/服务或失败错误；如条件允许，给 `CADisplayMode preferredScale`/`MGGetFloat32Answer("main-screen-scale")` 与实际 `(wxh/scale)` 加只读打印，直接确认 3.0 与断言消失。
3. **最小修复后构建 v69**：保持 RAM-only，不改 GPT/UFS/unixnu/NVRAM，不改厂商 PE32，不手改 kernel.json/payload.json，不绕门禁；先静态核对 + TOML/YAML/validate/test-adt/test-upstream，CI 成功后再做最多一次实机；目标：SpringBoard/backboardd 持续运行、主画面动态更新并出现真实锁屏/SpringBoard UI；触控仍按阶段 D 另做。若首次失败，归档完整错误/退出原因与调用进程后再评估下一最小动作，不盲跑。
4. **交付同步**：更新 `porting.toml`、`docs/2026-12-22-v68-mg-cache-preseed.zh.md`、`HANDOFF.md`、`v68/evidence-v68/runtime/runtime_result.json`、`v68/manifest-v68.json`、`v68/SHA256SUMS-v68.txt`、`v68/evidence-v68/runtime/v68-runtime-manifest.csv`；VM commit/push fork，Windows 同步 `sync\` 并逐文件 SHA-256 MATCH；大文件不入 Git。

## 5. 硬约束（继续有效）

1. 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 set_active（除非用户明确批准回滚）。
2. 不改厂商 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化任何 fail-closed 门禁；失败日志原样归档。
3. 每轮先静态核对/反汇编 + CI 成功，最多一次 RAM-only 实机；未实机观察前不得写已进锁屏/桌面/触控可用。
4. VM 是唯一 Git 真源（只推 fork `https://github.com/luuuzzzz/UniXNU-fairlady.git`，`origin` 为 gh-proxy 上游不要推）；大文件（img/macho/zip/bmp/jpg/evidence）不入 Git，用 tar + SHA-256 清单同步；Windows 无 git 的环境限制记录为已知限制。
5. 自动暂停：需用户物理强重启/插机/进 bootloader/拍屏；需改 GPT/写 UFS/set_active；需改 PE32/绕门禁；已进真实锁屏需目视确认。当前无需用户操作（Android 已自动回连）。

## 6. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-22-v68-mg-cache-preseed.zh.md`。
- 记录：`porting.toml`（device.summary + firmware findings/completion/limits/next_action/evidence v68 条目）、`HANDOFF.md`。
- 运行归档：`v68/evidence-v68/runtime/runtime_result.json`、`v68-runtime-manifest.csv`、`v68_screens_contact.jpg`、`v68_screen_085_107p9s.jpg`；`v68/evidence-v68/windows/v68/`（106 文件 + `v68-windows-evidence.zip`）。
- 构建产物：`v68/kernel-v68.macho`、`v68/kernel-v68.json`、`v68/Mu-fairlady-payload-v68.img`、`v68/payload-v68.json`、`v68/Mu-fairlady-v68.img`、`v68/run-v68.ps1`、`v68/gh-xnu-51138885676/v68-artifact.zip`、`v68/ci/xnu-51138885676-success.json`、`v68/static-checks.log`、`v68/verify-v68.log`、`v68/payload-build-v68.log`。
- Windows：`C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v68\`（含 `fastboot_v68.log`、`run-v68.out.txt`、`run-v68.rc.txt`、94 live-log、8 BMP、`v68_screen_085_107p9s.jpg`、`v68-windows-evidence.zip`）；VM↔Windows 同步以 `v68-runtime-manifest.csv`/`SHA256SUMS` 逐文件核对。
- Windows 无 git 为已知环境限制；以 VM `git status`/commit/CI 为准。
