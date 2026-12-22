# v68：内核在 RAM-only APFS Data 预置 `com.apple.MobileGestalt.plist` 缓存（`main-screen-scale=3.0`）与 CI 获配阻塞（fairlady / SM8850）

- 日期：2026-12-22
- 设备：OnePlus 15T fairlady（PLZ110 / SM8850，16GB RAM，AA616_P_7_A0020 1216×2640，synaptics-s3910，Flyme 12.7 基线）
- 模式：**仅 RAM-only**（`fastboot boot Mu-fairlady-v68.img` → `fairlady-uefi` → `fastboot stage payload` → `oem ramdisk`；CPU0 常驻 loader + CPU4 跑 XNU）
- 约束遵守：未写 UFS/GPT、未重分区、未重写 unixnu/NVRAM、未 flash/erase、未持久化 set_active、未改厂商 PE32、未手改 `kernel.json`/`payload.json` 资格、未跳过或弱化任何 fail-closed 门禁。
- 结论先行：**v68 代码与门禁已提交并推送 fork（commit `bcc1e95`），但内核 `xnu.yml` 自 17:05 UTC 起持续因 GitHub hosted macOS runner 未获配而 cancelled/queued（0 steps），因此 v68 内核/payload 尚未产出，未做 RAM-only 实机，未编写 v68 运行证据；设备上一轮 v67 实机仍停在 `V31 LOGO MODE` 占位，不是锁屏/桌面。**

## 1. 本轮目标

v67 已确认：SpringBoard ×3 + chronod ×1 在 `FBSDisplayMode cannot be configured as requested` 断言，均拿到 `(1206x2622/0)`、`preferredScale=0`；`display-scale` 从未被 IOKit 请求，`screen-parameters` getter 未执行，唯一一次 `/chosen/display-rotation=0` 读取来自 `MobileGestaltHelper`。

v68 的最小假设：`CADisplayMode -[CADisplayMode preferredScale]`（`0x183f47ef8`）在私有槽为 0 且 bit4 置位时，调用 `MGGetFloat32Answer("main-screen-scale", 2.0)`；该 key 在 MG 表中为 type=7（float）、cache slot `0x1ca`（458）、getter `0x1b22b1c24` 本地 fastpath。若 MG 进程内缓存先加载一份合法的 `com.apple.MobileGestalt.plist`（CacheVersion=23G90、CacheUUID 匹配、CacheData 长度 6309、slot 458 float=3.0 且 valid=1），则 `MGGetFloat32Answer` 缓存快路径直接返回 3.0，使 `preferredScale` 0→3，从而让 FBSDisplayMode 走非零分支通过 validityCheck。

## 2. 代码修改（已提交推送）

- 分支 / fork：`bringup/m0-build-chain` / `luuuzzzz/UniXNU-fairlady`
- 实现 commit：`bcc1e95c36fddf9d172d809288b995cbb5980166`（3 files，+497）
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
- 静态门禁（`v68/static-checks.log`，747 B，SHA-256 `485821a17907597e50f63247a767c7bb763ae75cee63071cdc8f4bd1d68804c4`）：`bash -n` OK；PyYAML safe_load `xnu.yml` OK；`FairladyV68State`、`fairlady_v68_prepare_mg_cache`、`fairlady_v68_mkdir_p`、`fairlady_v68_b64_48`、`com.apple.MobileGestalt.plist`、`89FC2129-F3A9-4A89-A692-030004C25826`、`0x15e8U + 0x01caU`、`0x0e50U + 2U`、`V68=%u,%d,%u,%u,%u`、`fairlady_v68_format_extra`、`fairlady_v68_extra[64]`、`fairlady_early_log_event(6840U` 及 4 条 gate marker 全 OK；`git diff --check` OK。
- note 长度静态复核：v67 实机末帧 V61BRK note 实测 987 B，追加 `" V68=%u,%d,%u,%u,%u"` 最坏约 19 B → ≤1006 B < `fairlady_v61_note[1024]`（未编译实测）。
- C 单测：6,309 B raw 经 21 块 base64 编码为 8,412 B，与 Python `base64` 完全一致。

## 3. 静态取证结论（v68 依据）

### 3.1 MG key 与 getter

- MG 表基址 `0x1f1e4be38`，stride 160：
  - `main-screen-scale` idx 562，raw flags=`0x000c`，cache_idx=`0x01ca`(458)，type=7(float)，getter `0x1b22b1c24`（flags `0x0c` 本地 fastpath → `mov w0,#4; b 0x1b22ad59c`）。
  - `screen-parameters` idx 918，flags=`0x000e`，cache_idx=`0x01cb`(459)，type=1(CFData)，getter thunk `0x1b22cabac`→`0x1b22ba89c`（flags `0x0e` 走 server XPC）。
- 旧混淆串 `SNfDJgQFV2Xj7+WnozcJPw`（cstr `0x1b231c187`）**不是** `main-screen-scale` 实际来源；`screen-parameters` getter 实际 key 串为 `oBbtJ8x+s1q0OkaiocPuog`（cstr `0x1b231963d`，CFString `0x1f1ead7c0`）。
- `MGCopyAnswer` `0x1b22a9100`→lookup `0x1b22a9694`→cache lookup `0x1b22a9a68`（slot≤0x2bc；mutex `+0x9b0`；values 基址 `0x1eccf0000+0xe18`；valid 基址 `+0x2400+idx`；type7→`CFNumberCreate(NULL,5,&slot)`）。首次 cache lookup → `0x1b22aa97c` → pred `+0xab0` → `0x1b22aa1f4(w0=1)` → loader `0x1b22aa204` → `0x1b22a9c44` open/stat/malloc/read + CF plist parser stub `0x1b25a28b0` → `0x183524c7c` → `0x18351f378`。

### 3.2 MG plist loader 校验与缓存覆盖

- 根 dict `CacheExtra` 非空（`CFDictionaryGetValue("9UCjT7Qfi4xLVvPAKIzTCQ")` 任意值即可）；`CacheVersion` CFEqual 全局 `0x1e5d165a0` 的 ProductBuildVersion=`23G90`（`__CFCopySystemVersionDictionary`）；`CacheUUID` CFEqual `89FC2129-F3A9-4A89-A692-030004C25826`（CFString `0x1f1ebdd80`）；`CacheData` 必须为 CFData 且长度 `0x18a5`(6,309)。
- 加载：`w23!=0` 时 mutex lock → `CFDataGetBytePtr` → memcpy 到 `0x1eccf0000+0xe18` → `0x1b22f2eb4`（清 flags bit3==0 或 type mask `0x71f` 的槽，保留 type5/6/7 且 flags bit3==1 的槽，含 slot 458）→ loaded=1 → 枚举 CacheExtra 空 dict 成功。
- `__MGWriteCache 0x1b22f2240` 写盘掩码 `0x71f` 不含 type7；`__MGRebuildCache 0x1b22f2b94` 先调 `0x1b22af4e4` 返回 1 跳过重建。运行时是否覆盖 plist 待实机确认（v68 遥测 note 与 live ring 可观察）。

### 3.3 `CADisplayMode preferredScale` 与 FBSDisplayMode 验证

- `-[CADisplayMode preferredScale]` `0x183f47ef8`：私有字段 `+32` 非 0 直接返回；否则 bit4 时读 CFString `main-screen-scale`（`0x1ee995080`），`fmov s0,2.0; bl MGGetFloat32Answer 0x186bea850; fcvtzu`；若 MG 返回 0.0 则 preferredScale=0。
- FBSDisplayMode designated init `0x1a473eb0c`；`_initWithCADisplayMode:scale:rotation:` `0x1a473e230`；工厂约 `0x1a473d6d8`；caller 传 x2 width、x3 height、x4 preferredScale、d0 scaleOverride（主屏 0.0）、d1 refreshRate（~60Hz）、x5 gamut、x6 hdr、x7 rotation、栈 virtual/validityCheck。callee 存 `+8` width / `+0x10` height / `+0x18` preferredScale / `+0x30` gamut / `+0x38` hdr / `+0x40` rotation / `+0x48` virtual；description 读 `+0x18` 显示为 `/0`。
- validityCheck：preferredScale==-1 fail；height/width+1<2 fail；**preferredScale!=0** 要求 d9≥0、d8>0、gamut<2、hdr 合法、rotation<4 即通过；**preferredScale==0** 调 `0x1a564fd30(d9)`→`0x190768724` `fabs(d0)<2^-52`，随后要求 d8>0、d9≥0 且 `tbnz w0,#0, fail`——主屏 scaleOverride=0.0 时 preferredScale=0 必失败（`brk #0 @0x1a473ed60`，cold.1 `0x1a473ed4c`、cold.2 `0x1a473ed00`）。
- 结论：`main-screen-scale=3` 后 preferredScale=3 走非零分支应通过 validity；width/height 1206x2622 **不要求等于** 1216x2640 即可过 check，v68 boot args 保持 v67 不变（`fbwidth=1206 fbheight=2622 fbpitch=460`），是否改 fbwidth/fbheight 待实机后再定。
- 显示驱动侧核对（沿用 v67 分析）：annibale `MiniIOMobileFramebuffer.cpp` `gFBScale=TUNABLE("fbscale",0)`；仅 `gFBScale!=0 && gFBScale!=3` 时改写 `/chosen display-scale` 与 `/product artwork-scale-factor`；`publishModes()` 仅 TimingElements(timing ID=1)，无独立 scale/display mode 发布；`MiniFramebufferUserClient.inc` 未知 selector 打 `selector %u not implemented` 清零返回 success，无 GetScale。`/product` artwork-scale-factor=3（402×874@3），物理面板 1216×2640。
- `screen-parameters` getter `0x1b22ba89c`：先 helper(`IODeviceTree:/chosen`, `display-scale`, default 0, arg0, logflag 1) 存 w19，再无条件读 `display-rotation` default -1；组装 24 B CFData（`+0` w23, `+4` w22, `+8` w21, `+0xc` float(scale), `+0x10` rotation rad, `+0x14` w8）。v67 实机 `display-scale` 从未请求，故 v68 改走 main-screen-scale 缓存快路径，不依赖该 server getter。

### 3.4 v67 实机基线（对照）

- 唯一一次 v67 RAM-only 实机（2026-12-22，Windows）：`run-v67.ps1` 22:48:19 开始；10.8s 见 bootloader；`fastboot boot` 0.264s；27.2s 见 `fairlady-uefi`；`fastboot stage payload` 4.811s；`oem ramdisk`；120s 窗收 92 live-log + 8 BMP；120.22s `oem reboot` exit 0；132.98s Android ADB `3B164G01TZH00000` 回连；panic=0；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.428s`。
- 4 个独立 BRK FBSDisplayMode 断言：SpringBoard pid `0x1b`/`0x7a`/`0xa7` 与 chronod pid `0x66`，全部 `(1206x2622/0)`、`esr=f2000000 pc=lr=1b4e1ad60`。
- 屏幕 5 张 JPG 目视全部为 `V31 LOGO MODE S6.45 S6.27 SIGS_OK` 占位，非锁屏/桌面，触控未验证。

## 4. 本轮 CI：firmware 成功，xnu 持续无 runner

### 4.1 firmware.yml

| 项 | 值 |
| --- | --- |
| run | `51118044397` / push `bcc1e95` |
| 结果 | **success** 2026-12-22 17:05:16Z→17:10:27Z（5m11s） |
| job / artifact | `build`；`fairlady-uefi-67` 1,492,616 B（artifact id `17572811770`） |
| 下载裸 FD | `v68/gh-firmware-51118044397/fairlady-uefi-67/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd` 3,145,728 B SHA-256 `7c5cfbe2106dd9f318faf17d71fa7e81c5dbf2754e2cc558707f6a48a7e49cba` |
| 说明 | 与 v67 裸 FD `d42da812…e6c3` 不同（artifact 1,492,616 vs v67 1,492,782），属构建非确定性/提交信息差异；`bcc1e95` 未改 `uefi-overlay/**` 或 firmware workflow，firmware 源码未变。沿用既有策略复用已验证 v66/v67 boot image `Mu-fairlady-v67.img`（3,313,664 B SHA `2de26c5d…f13d0`），复制为 `v68/Mu-fairlady-v68.img`；尚无证据需重打 boot image。 |
| 元数据 | `v68/ci/firmware-51118044397.json`、`-jobs.json`、`-artifacts.json` |

### 4.2 xnu.yml（hosted macOS runner 未获配）

| run | 分支 / headSha | 标签/改动 | 结果 |
| --- | --- | --- | --- |
| `51118088020` | `bringup/m0-build-chain` / `bcc1e95` | workflow_dispatch | 17:05:28Z created，持续 queued 0 steps，17:18:32Z 手动 cancel（capacity） |
| `51121063703` | `bringup/m0-build-chain` / `bcc1e95` | 主分支 dispatch | 17:18:39Z created；attempt 1 17:33:43 failure（cancelled，steps=[]）；attempt 2 17:35:48→17:50:50 failure；attempt 3 17:51:30→18:06:33 failure；attempt 4 18:07:48→18:22:50 failure；attempt 5 18:23:25→18:38:27 failure；之后 watcher 自动 `gh run rerun` 重排，仍 queued/failure 循环 |
| `51136668159` | `ci/v68-macos15-arm64` / `ffaec9b` | 仅把 `runs-on: macos-15-intel` 改为 `macos-15` | 18:30:10Z created；attempt1 18:30:10→18:45:15 failure、attempt2 18:46:09→19:01:11 failure，之后自动重排；同样 15min runner-not-acquired |
| `51136949088` | `ci/v68-macos14-arm64` / `ab04e33` | `macos-14` | 18:31:24Z created→18:31:27Z cancelled，0 steps（立即失败） |
| `51137507817` | `ci/v68-macos13` / `7286a32` | `macos-13` | 18:33:58Z queued→18:56:46Z 手动 cancel（排队超 20min 无 runner） |
| `51138885676` / `51140104574` / `51142383185` / `51143561690` / `51145814337` | `ci/v68-intel-b` / `-c` / `-d` / `-e` / `-f`（headSha 均 `bcc1e95`） | 轻量 branch ref（concurrency 按 ref 分组） | 全部 queued/failure 0 steps，无 runner |
| `51160338956` | `ci/v68-macos26` | `runs-on: macos-26`（20:20:48Z dispatch） | 截至 20:32Z attempt 1 queued，0 steps |
| 其余 | `ci/v68-intel-c`(`51140104574`)、`ci/v68-intel-e`(`51143561690`) | 轻量 branch ref | attempt 分别 failure（cancelled，steps=[]）；无 runner |

截至 2026-12-22 20:32Z 汇总：主分支 `51121063703` attempt 11 queued；arm64 `51136668159` attempt 8 queued；intel-b `51138885676` attempt 7 failure（job cancelled、steps=[]）；intel-d `51142383185` attempt 6 queued；intel-f `51145814337` attempt 5 queued；macos26 `51160338956` attempt 1 queued。元数据 `v68/ci/final-xnu-{id}.json` 与 `-jobs.json`。

- 已确认 fork `luuuzzzz/UniXNU-fairlady` 为 public repo（Actions 配额不是原因）；GitHub status API 查询 `Actions operational`；所有失败 job 均 `conclusion=cancelled`、`steps=[]`，GitHub annotation 为 `The job was not acquired by Runner of type hosted even after multiple attempts`——属 runner 基础设施/排队容量问题，非代码、配置、patch 或门禁错误。
- 主分支未获得成功 attempt；为增加获配概率建立的临时分支仅改 workflow `runs-on`（`ci/v68-macos15-arm64`）或只作轻量 ref，未改主分支 `bcc1e95` 的代码/门禁。
- 元数据：`v68/ci/xnu-51121063703-attempt1.json`、`-attempt1-jobs.json` 至 `-attempt5-jobs.json`；临时分支 runs 元数据/日志见 `v68/ci-watch.log`。
- 等待机制：repo 内 `v68/ci-watch.sh`（未提交）每 25s 轮询 6 个 run，对 `completed+failure+cancelled:0` 自动 `gh run rerun`；成功退出 42，真实编译失败（steps>0）退出 43，360 次超时退出 44。旧 watcher 日志停在 20:20:20Z iter72；已于 20:35:12Z 用 `setsid nohup` 重启（PID 1173，日志追加），并把 macos26 run 加入轮询。日志 `v68/ci-watch.log`。

### 4.3 截至本文件归档时状态

- **无 v68 内核产物**：`v68/kernel-v68.macho` 不存在，`v68/kernel-v68.json` 不存在，artifact `fairlady-xnu-*` 未产出。
- **无 v68 payload**：`v68/Mu-fairlady-payload-v68.img`、`v68/payload-v68.json`、`v68/verify-v38-payload.log` 均未生成；`v68/payload-root/Payloads/kernel.macho` 仍为复制自 v67 的旧内核，尚未替换。
- **未做 v68 实机**：按“先静态核对 + CI 成功，最多一次 RAM-only 实机”的硬约束，v68 未上机；`device_runtime_tested=false`。设备上最后一次实机为 v67（见 §3.4），屏幕仍 `V31 LOGO MODE`，不是锁屏/桌面，触控未验证。
- `v68/run-v68.ps1` 已由 `v67/run-v67.ps1` 文本替换 `v67→v68` 生成（UTF-8 BOM；SHA-256 `59487fe210e1137988710df41ab37e4610073ea8f033f155ad6986a85aa6bace`），但 **payload 期望 SHA-256 仍是占位 `__PAYLOAD_SHA256__`**，待 v68 payload 生成后替换；不得以此脚本上机。

## 5. 已准备/待完成文件

- 已准备（VM repo `v68/`）：
  - `Mu-fairlady-v68.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（copy 自 v67）。
  - `gh-firmware-51118044397/fairlady-uefi-67/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd` 3,145,728 B SHA `7c5cfbe2106dd9f318faf17d71fa7e81c5dbf2754e2cc558707f6a48a7e49cba`。
  - `run-v68.ps1`（payload SHA 占位）；`payload-root/`（kernel 仍 v67）；`static-checks.log`；`ci-watch.sh` / `ci-watch.log`；`ci/` 元数据。
- 待 CI 成功后执行：

```bash
cd /home/user/build/unixnu-fairlady
# 从成功 run 下载 artifact 并落盘 v68/kernel-v68.macho + v68/kernel-v68.json（不改资格）
python3 tools/build-fairlady-payload.py --kernel v68/kernel-v68.macho \
  --payload-root v68/payload-root --output v68/Mu-fairlady-payload-v68.img \
  --manifest v68/payload-v68.json \
  --ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr \
  --trust-cache v33/fairlady-trustcache.bundle
python3 tools/verify-v38-final-payload.py --payload v68/Mu-fairlady-payload-v68.img \
  --manifest v68/payload-v68.json --board board.toml --kernel v68/kernel-v68.macho
```

- 之后：替换 `v68/run-v68.ps1` payload 期望 SHA-256 → VM/Windows 同步 → Windows 单次 RAM-only 实机（最多一次）→ 归档 `v68/evidence-v68`、`runtime_result.json`、manifest、`SHA256SUMS-v68.txt` → 更新 porting.toml/docs/HANDOFF 并双端同步校验。
- 注意首次组装 payload 必须带 `--ramdisk-name owner-data-44gib.dbr`（v67 首次漏传导致 initrd 名称与 `unixnu.toml` 不一致失败）；v67 使用 `--size-mib 160`、content_bytes 140,097,051，文内命令未显式带 `--size-mib` 时应先核对脚本默认值或补 `--size-mib 160`。

## 6. 当前阻塞点与下一最小动作

1. **阻塞点**：GitHub hosted macOS runner 长时间无容量，`xnu.yml` 无法完成 v68 编译；所有重排/换标签/换临时 ref 均未获配 runner。无内核产物则不能做 v68 payload 与实机。
2. **下一最小动作（不改变约束）**：
   - 继续保持 watcher 对 `bringup/m0-build-chain`（及临时 intel/arm64/macos26 ref）的自动重排；任一 run 获得 runner 并成功，立即核对 provenance（哪条分支/headSha、是否仅 workflow runner 行不同），下载 artifact。
   - 成功后按 §5 命令组装 v68 payload、`verify-v38-final-payload.py`、更新 `run-v68.ps1` SHA，再同步 Windows 做一次 RAM-only 实机。
   - 若 CI 短时间仍不可用：不改主分支门禁，不手工改 kernel/payload 资格，不绕 CI 上机；记录为基础设施阻塞并保留本地/远程状态，待 runner 恢复续跑。
3. **实机重点观察**（若 v68 成功构建并获准实机）：
   - live-log 中 `V68=<ok>,<err>,<phase>,<file_size>,<readback>` 与 `W68=<ok> e=<err> p=<phase> b=<bytes> s=<size> r=<readback>`，确认 phase=5、size=8806、readback 成功。
   - SpringBoard/chronod 的 FBSDisplayMode 断言是否从 `(1206x2622/0)` 变为 `preferredScale=3` 且不再触发；若仍断言，归档新 `(widthxheight/scale)` 与实际读取值。
   - 若 MG 缓存被运行时覆盖或 loader 校验失败，依据 err/phase/readback 最小调整（下一轮再改，不盲跑）。
   - 观察屏幕是否从 `V31 LOGO MODE S6.45` 切到真实 SpringBoard/BackBoard 渲染；未目视确认前不写“已进桌面/触控可用”。
4. **无需用户操作（当前）**：本阻塞为 CI 排队，不需要强重启/插机/拍照/授权；未写盘、未实机。

## 7. 硬约束（继续有效）

1. 不重写/修改 GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 set_active（除非用户明确批准回滚）。
2. 不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化任何 fail-closed 门禁；失败日志原样归档。
3. 每轮先静态核对/反汇编 + CI 成功，最多一次 RAM-only 实机；未实机观察前不写“已进锁屏/桌面可操作/触控可用”。
4. VM 是唯一 Git 真源；大文件不入 Git；双端同步必须逐文件 SHA-256 MATCH。
5. 自动暂停：需用户物理强重启/插机/进 bootloader/拍屏；需写 GPT/UFS/set_active；需改 PE32/绕门禁；已进真实锁屏需目视确认。